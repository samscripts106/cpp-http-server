#include "server/Server.hpp"
#include "http/HttpRequest.hpp"
#include "http/HttpParser.hpp"
#include "http/HttpResponse.hpp"
#include "network/Socket.hpp"

#include <iostream>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <sys/time.h>
#include <chrono>
#include <poll.h>
#include <signal.h>
#include <cerrno>
#include <pthread.h>
#include <utility>
#include <algorithm>
#include <cctype>
#include <sstream>
#include <memory>
#include <cstring>
#include <stdexcept>

// Set when the server receives a shutdown signal.
volatile sig_atomic_t shutdown_requested = 0;

// Signal handler: only performs an async-signal-safe assignment.
void handleShutdownSignal(int signal_number) {
    shutdown_requested = signal_number;
}

// INITIALIZE THE SERVER WITH A FIXED-SIZE WORKER POOL
Server::Server(const ServerConfig& config)
    : config(config),
      thread_pool(config.thread_count, config.max_queue_size) {

    if (config.host.empty()) {
        throw std::invalid_argument("Server host cannot be empty");
    }

    if (config.port < 1 || config.port > 65535) {
        throw std::invalid_argument("Invalid server port");
    }

    if (config.backlog <= 0) {
        throw std::invalid_argument("Backlog must be positive");
    }

    if (config.max_header_size == 0 || config.max_body_size == 0) {
        throw std::invalid_argument("HTTP size limits must be positive");
    }

    if (config.request_timeout.count() <= 0 ||
        config.socket_timeout.count() <= 0) {
        throw std::invalid_argument("Timeouts must be positive");
    }
}

bool shouldKeepAlive(const HttpRequest& request) {
    auto connection = request.headers.find("connection");

    // HTTP/1.1 connections stay open by default.
    if (connection == request.headers.end()) {
        return true;
    }

    std::string value = connection->second;

    // Normalize the header value to lowercase.
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char c) {
            return std::tolower(c);
        }
    );

    // Connection header values are comma-separated tokens.
    std::stringstream tokens(value);
    std::string token;

    while (std::getline(tokens, token, ',')) {
        // Remove leading and trailing whitespace.
        size_t start = token.find_first_not_of(" \t");
        size_t end = token.find_last_not_of(" \t");

        if (start == std::string::npos) {
            continue;
        }

        token = token.substr(start, end - start + 1);

        // "close" takes priority over other connection tokens.
        if (token == "close") {
            return false;
        }
    }

    return true;
}

// COMMUNICATES WITH THE PARTICULAR CLIENT
void Server::handleClient(int client_fd) {
    // Configure receive and send timeouts for this client socket
    timeval timeout{};
    timeout.tv_sec = config.socket_timeout.count();
    timeout.tv_usec = 0;

    if (setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == -1) {
        perror("setsockopt SO_RCVTIMEO");
        return;
    }

    if (setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == -1) {
        perror("setsockopt SO_SNDTIMEO");
        return;
    }

    int no_sigpipe = 1; //Prevent SIGPIPE from terminating the server if the client disconnects 
    if (setsockopt(client_fd, SOL_SOCKET, SO_NOSIGPIPE, &no_sigpipe, sizeof(no_sigpipe)) == -1){
        perror("setsockopt SO_NOSIGPIPE");
        return;
    }

    // Stores bytes belonging to subsequent requests
    std::string pending_data;

   while (true){
    RequestReadResult read_result = readRequest(client_fd, pending_data);

    // Handle socket/network failures separately
    if (read_result.transport_error) {
        std::cerr << "Request reception failed due to a socket error\n";
        return;
    }

    // Handle known HTTP errors
    if (read_result.status_code != 0) {
        HttpResponse error_response;

        error_response.status_code = read_result.status_code;
        error_response.status_message = read_result.status_message;
        error_response.body = read_result.status_message;

        sendAll(client_fd, error_response.toString());
        return;
    }

    // No complete request was received
    if (read_result.request.empty()) {
        std::cerr << "Failed to receive request\n";
        return;
    }

    std::string& request = read_result.request;

    HttpRequest parsed_request = parsedRequest(request);

    if (!parsed_request.valid) {
        HttpResponse response;

        if (parsed_request.unsupported_method) {
            response.status_code = 405;
            response.status_message = "Method Not Allowed";
            response.body = "Method Not Allowed";
        } else {
            response.status_code = 400;
            response.status_message = "Bad Request";
            response.body = "Bad Request";
        }

        sendAll(client_fd, response.toString());
        return;
    }

    std::cout << "Method: " << parsed_request.method << '\n';
    std::cout << "Path: " << parsed_request.path << '\n';
    std::cout << "Version: " << parsed_request.version << '\n';

    for (const auto& [key, value] : parsed_request.headers) {
        std::cout << key << " = " << value << '\n';
    }

    size_t header_end = request.find("\r\n\r\n");
    size_t body_start = header_end + 4;

    parsed_request.body = request.substr(body_start, read_result.content_length);

    std::cout << "Request Body: " << parsed_request.body << '\n';

    HttpResponse response = router.route(parsed_request);

    response.keep_alive = shouldKeepAlive(parsed_request);

    if (!sendAll(client_fd, response.toString())){
        std::cerr << "Failed to send response\n";
        return;
    }

    //Close the connection if the client requested it.
    if (!response.keep_alive) return;
   }
}

// SEQUENTIAL HANDLING OF MULTIPLE CLIENTS
void Server::start() {
    shutdown_requested = 0;

    Socket server_socket = createListeningSocket(
        config.host,
        config.port,
        config.backlog
    );

    if (!server_socket) {
        std::cerr << "Failed to create listening socket\n";
        return;
    }

    int server_fd = server_socket.get();

    std::cout << "Server listening on "
          << config.host << ":" << config.port << '\n';

    // Configure handlers for shutdown signals.
    struct sigaction shutdown_action{};

    shutdown_action.sa_handler = handleShutdownSignal;
    sigemptyset(&shutdown_action.sa_mask);
    shutdown_action.sa_flags = 0;

    if (sigaction(SIGINT, &shutdown_action, nullptr) == -1 ||
        sigaction(SIGTERM, &shutdown_action, nullptr) == -1) {
        perror("sigaction");
        return;
    }

    // Unblock shutdown signals only in the main server thread.
    sigset_t shutdown_signals;
    sigemptyset(&shutdown_signals);
    sigaddset(&shutdown_signals, SIGINT);
    sigaddset(&shutdown_signals, SIGTERM);

    int mask_result = pthread_sigmask(SIG_UNBLOCK, &shutdown_signals, nullptr);

    if (mask_result != 0) {
        std::cerr << "Failed to unblock shutdown signals: "
                << std::strerror(mask_result) << '\n';
        return;
    }

    while (!shutdown_requested) {
        // Wait for incoming connections, checking shutdown periodically.
        pollfd listener{};
        listener.fd = server_fd;
        listener.events = POLLIN;

        int poll_result = poll(&listener, 1, 250);

        if (shutdown_requested) {
            break;
        }

        if (poll_result == -1) {
            if (errno == EINTR) {
                continue;
            }

            perror("poll");
            break;
        }

        if (poll_result == 0) {
            continue; // No connection yet; check shutdown signal again.
        }

        if (listener.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            std::cerr << "Listening socket encountered an error\n";
            break;
        }

        if (!(listener.revents & POLLIN)) {
            continue;
        }
        int client_fd = accept(server_fd, nullptr, nullptr);

        if (client_fd == -1) {
            perror("accept");
            continue;
        }

        // Immediately take ownership of the accepted client socket.
        auto client_socket = std::make_unique<Socket>(client_fd);

        // Do not submit a newly accepted connection if shutdown was requested.
        if (shutdown_requested) {
            break; // client_socket automatically closes the accepted socket
        }

        // Keep the descriptor available for the queue-rejection response.
        int fd = client_socket->get();

        // Create a move-only task that exclusively owns the client socket.
        MoveOnlyTask task([this, socket = std::move(client_socket)]() {
            handleClient(socket->get());
        });

        // Submit the task to the thread pool.
        bool accepted = thread_pool.enqueue(std::move(task));

        if (!accepted) {
            HttpResponse response;
            response.status_code = 503;
            response.status_message = "Service Unavailable";
            response.body = "Server is currently overloaded";

            timeval timeout{};
            timeout.tv_sec = config.socket_timeout.count();
            timeout.tv_usec = 0;

            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
            sendAll(fd, response.toString());

            std::cerr << "Connection rejected: task queue is full\n";
        }
    }
    
    std::cout << "Server stopped accepting connections.\n";
}

// RECEIVING DATA FROM CLIENT
RequestReadResult Server::readRequest(int client_fd, std::string& pending_data) {
    RequestReadResult result;

    //Start with bytes left over from the previous request
    std::string& request = result.request;
    request = std::move(pending_data);
    pending_data.clear();

    char buffer[1024];

    // Phase 1: Receive HTTP headers
    size_t header_end = request.find("\r\n\r\n"); //Check whether pending_data already contains complete headers.

    // The entire request must arrive within the configured request timeout
    const auto request_deadline =
    std::chrono::steady_clock::now() + config.request_timeout;

    while (header_end == std::string::npos) {
        // Calculate remaining time before the total request deadline
        auto remaining = request_deadline - std::chrono::steady_clock::now();

        if (remaining <= std::chrono::steady_clock::duration::zero()) {
            result.status_code = 408;
            result.status_message = "Request Timeout";
            return result;
        }

        auto remaining_us =
            std::chrono::ceil<std::chrono::microseconds>(remaining).count();

        timeval timeout{};
        timeout.tv_sec = remaining_us / 1'000'000;
        timeout.tv_usec = remaining_us % 1'000'000;

        // Make recv() wait only for the time remaining in the total deadline
        if (setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == -1) {
            perror("setsockopt SO_RCVTIMEO");
            result.transport_error = true;
            return result;
        }

        ssize_t bytes_received = recv(client_fd, buffer, sizeof(buffer), 0);

        if (bytes_received == -1) {
            if (errno == EINTR) continue;

            // Client forcibly reset the TCP connection
            if (errno == ECONNRESET) {
                result.transport_error = true;
                return result;
            }

            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // No bytes received: the keep-alive connection was simply idle 
                if (request.empty()) return result;

                // A request started but its headers were not completed 
                result.status_code = 408;
                result.status_message = "Request Timeout";
                return result;
            }

            perror("recv");
            result.transport_error = true;
            return result;
        }

        if (bytes_received == 0) {
            // Client disconnected before completing the HTTP headers
            if (!request.empty()) {
                result.status_code = 400;
                result.status_message = "Bad Request";
            }
            return result;
        }

        request.append(buffer, bytes_received);

        // Search for the end of the HTTP headers
        header_end = request.find("\r\n\r\n");

        // Reject headers that exceed the configured size limit
        if (header_end == std::string::npos && request.size() > config.max_header_size) {
            std::cerr << "HTTP headers exceed maximum allowed size\n";
            result.status_code = 431;
            result.status_message = "Request Header Fields Too Large";
            return result;
        }

        // Also reject if the header terminator itself is beyond the limit
        if (header_end != std::string::npos && header_end + 4 > config.max_header_size) {
            std::cerr << "HTTP headers exceed maximum allowed size\n";
            result.status_code = 431;
            result.status_message = "Request Header Fields Too Large";
            return result;
        }
    }

    // Validate header size even when complete headers were already present
    // in pending_data from a previous pipelined request.
    if (header_end + 4 > config.max_header_size) {
        std::cerr << "HTTP headers exceed maximum allowed size\n";
        result.status_code = 431;
        result.status_message = "Request Header Fields Too Large";
        return result;
    }

    // Phase 2: Determine expected request size using HttpParser
    size_t content_length = 0;
    int framing_status = 0;
    std::string framing_message;

    if (!extractContentLength(
            request,
            header_end,
            content_length,
            framing_status,
            framing_message
        )) {

        std::cerr << "Invalid or unsupported request framing\n";

        result.status_code = framing_status;
        result.status_message = framing_message;

        return result;
    }

    result.content_length = content_length;

    // Reject request bodies exceeding the configured limit
    if (content_length > config.max_body_size) {
        result.status_code = 413;
        result.status_message = "Content Too Large";
        return result;
    }

    // Phase 3: Receive remaining body
    size_t body_start = header_end + 4;

    // Prevent integer overflow when calculating the expected request size
    if (content_length > request.max_size() - body_start) {
        result.status_code = 400;
        result.status_message = "Bad Request";
        return result;
    }

    size_t expected_size = body_start + content_length;

    while (request.size() < expected_size) {
        // Calculate remaining time before the total request deadline
        auto remaining = request_deadline - std::chrono::steady_clock::now();

        if (remaining <= std::chrono::steady_clock::duration::zero()) {
            result.status_code = 408;
            result.status_message = "Request Timeout";
            return result;
        }

        auto remaining_us =
            std::chrono::ceil<std::chrono::microseconds>(remaining).count();

        timeval timeout{};
        timeout.tv_sec = remaining_us / 1'000'000;
        timeout.tv_usec = remaining_us % 1'000'000;

        // Make recv() wait only for the time remaining in the total deadline
        if (setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == -1) {
            perror("setsockopt SO_RCVTIMEO");
            result.transport_error = true;
            return result;
        }

        ssize_t bytes_received = recv(client_fd, buffer, sizeof(buffer), 0);

        if (bytes_received == -1) {
            if (errno == EINTR) continue;

            // Client forcibly reset the TCP connection
            if (errno == ECONNRESET) {
                result.transport_error = true;
                return result;
            }

            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                result.status_code = 408;
                result.status_message = "Request Timeout";
                return result;
            }

            perror("recv");
            result.transport_error = true;
            return result;
        }

        if (bytes_received == 0) {
            // Client disconnected before completing the request body
            if (!request.empty()) {
                result.status_code = 400;
                result.status_message = "Bad Request";
            }
            return result;
        }

        request.append(buffer, bytes_received);
    }

    //Preserve any bytes beyond this request for the next readRequest() call
    if(request.size() > expected_size){
        pending_data = request.substr(expected_size);
        request.resize(expected_size);
    }

    return result;
}

// RECEIVES METHOD, PATH & HANDLER
void Server::registerRoute(
    const std::string& method,
    const std::string& path,
    Router::Handler handler
) {
    router.registerRoute(method, path, handler);
}

// SENDING THE RESPONSE TO THE CLIENT
bool Server::sendAll(int client_fd, const std::string& data) {
    size_t total_sent = 0;

    while (total_sent < data.size()) {
        ssize_t bytes_sent = send(
            client_fd,
            data.c_str() + total_sent,
            data.size() - total_sent,
            0
        );

        if (bytes_sent == -1) {
            if (errno == EINTR) continue;
            perror("send");
            return false;
        }

        if (bytes_sent == 0) return false;

        total_sent += bytes_sent;
    }

    return true;
}
