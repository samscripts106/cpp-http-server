#include "server/Server.hpp"
#include "http/HttpRequest.hpp"
#include "http/HttpParser.hpp"
#include "http/HttpResponse.hpp"
#include "network/Socket.hpp"

#include <iostream>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <charconv>
#include <algorithm>
#include <cctype>
#include <sys/time.h>
#include <cerrno>
#include <chrono>

constexpr size_t MAX_HEADER_SIZE = 16 * 1024; // 16KB header limit 

//RELIABLE CONTENT-LENGTH EXTRACTION
bool extractContentLength(
    const std::string& request,
    size_t header_end,
    size_t& content_length,
    RequestReadResult& result
){
    content_length = 0; //Default body size is zero if Content-Length is absent
    bool found = false; //Tracks whether we've already encopuntered Content-Length

    size_t request_line_end = request.find("\r\n");

    // Ensure the request line exists and ends before the header section
    if (request_line_end == std::string::npos ||
        request_line_end >= header_end) {
        result.status_code = 400;
        result.status_message = "Bad Request";
        return false;
    }

    size_t line_start = request_line_end + 2;

    while(line_start < header_end){
        size_t line_end = request.find("\r\n", line_start); //Find the end of the current header line 

        if(line_end == std::string::npos || line_end > header_end) line_end = header_end;

        std::string line = request.substr(
            line_start,
            line_end - line_start
        );

        size_t colon = line.find(':');

        if (colon == std::string::npos){
            result.status_code = 400;
            result.status_message = "Bad Request";
            return false;
        }

        std::string key = line.substr(0,colon);

        std::transform(key.begin(), key.end(), key.begin(),
            [](unsigned char c){
                return std::tolower(c);
            }
        ); //Normalize the name to lowercase because HTTP header names are case-insensitive 

        //Reject Transfer-Encoding becuase chunked decoding is not implemented yet
        if(key == "transfer-encoding"){
            result.status_code = 501;
            result.status_message = "Not Implemented";
            return false;
        }

        //Extract content-length
        if (key == "content-length"){
            if (found){
                result.status_code = 400;
                result.status_message = "Bad Request";
                return false;
            }

            std::string value = line.substr(colon+1);

            size_t start = value.find_first_not_of(" \t");
            size_t end = value.find_last_not_of(" \t");

            if (start == std::string::npos){
                result.status_code = 400;
                result.status_message = "Bad Request";
                return false;
            }

            value = value.substr(start,end-start+1);

            size_t parsed_length = 0;

            auto parse_result = std::from_chars(
                value.data(),
                value.data() + value.size(),
                parsed_length
            );

            if (parse_result.ec != std::errc{} || parse_result.ptr != value.data() + value.size()){
                result.status_code = 400;
                result.status_message = "Bad Request";
                return false;
            }

            if (parsed_length > 1024*1024){
                result.status_code = 413;
                result.status_message = "Content Too Large";
                return false;
            } //Reject request bodies larger than 1MB

            content_length = parsed_length;
            result.content_length = parsed_length;
            found = true;
        }
        line_start = line_end+2; //Move to the next header line
    }
    return true;
}

//COMMUNICATES WITH THE PARTICULAR CLIENT
void Server::handleClient(int client_fd) {
    int option = 1;

    //Configure receive and send timeouts for this client socket
    timeval timeout{};
    timeout.tv_sec = 5; //Maximum blocking time: 5 seconds
    timeout.tv_usec = 0;

    //SO_RCVTIMEO limits how long a blocking recv() waits for data
    if (setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == -1){
        perror("setsockopt SO_RCVTIMEO");
        return;
    }

    //SO_SNDTIMEO limits how long a blocking send() waits to make progress
    if (setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == -1){
        perror("setsockopt SO_SNDTIMEO");
        return;
    }

    //SO_NOSIGPIPE prevents unexpected killing of the server when any client disconnects
    if (setsockopt(client_fd, SOL_SOCKET, SO_NOSIGPIPE, &option, sizeof(option)) == -1) {
        perror("setsockopt SO_NOSIGPIPE");
        return;
    }

   RequestReadResult read_result = readRequest(client_fd);

    //If request reception failed due to a known HTTP error
    if(read_result.status_code != 0){
        HttpResponse error_response;

        error_response.status_code = read_result.status_code;
        error_response.status_message = read_result.status_message;
        error_response.body = read_result.status_message;

        sendAll(client_fd, error_response.toString());
        return;
    }

    //No complete request was received 
    if(read_result.request.empty()){
        std::cerr << "Failed to receive request\n";
        return;
    }

    std::string& request = read_result.request;

    HttpRequest parsed_request = parsedRequest(request);

    if (!parsed_request.valid) {
        HttpResponse response;

        if (parsed_request.unsupported_method) { //for unsupported HTTP methods
            response.status_code = 405;
            response.status_message = "Method Not Allowed";
            response.body = "Method Not Allowed";
        } else { //for invalid HTTP version or malformed requests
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

    std::cout<<"Request Body: "<<parsed_request.body<<'\n';

    HttpResponse response = router.route(parsed_request);

    std::string response_data = response.toString();

    if(!sendAll(client_fd, response_data)){
        std::cerr<<"Failed to send response\n";
    }
}

//SEQUENTIAL HANDLING OF MULTIPLE CLIENTS (Aceept Client1 -> Handle Client1 -> Close Client1 -> Accept Client2 -> Handle Client2 -> Close Client2 -> Repeat)
void Server::start(){
    int server_fd = createListeningSocket("127.0.0.1", 8080, 5);

    if(server_fd == -1) return;

    std::cout<<"Server listening on 127.0.0.1:8080\n";

    while(true){
        int client_fd = accept(server_fd, nullptr, nullptr);

        if(client_fd == -1){
            perror("accept");
            continue;
        }

        handleClient(client_fd);
        close(client_fd);
    }
    close(server_fd);
}

//RECEIVING DATA FROM CLIENT
RequestReadResult Server::readRequest(int client_fd){
    RequestReadResult result;
    std::string& request = result.request;
    char buffer[1024];

    //Phase-1: Receive HTTP headers
    size_t header_end = std::string::npos;

    //The entire request (headers + body) must arrive within 10 seconds
    const auto request_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);

    while(header_end == std::string::npos){
        //Calculate how much time remains before the total request deadline
        auto remaining = request_deadline - std::chrono::steady_clock::now();

        if(remaining <= std::chrono::steady_clock::duration::zero()){
            result.status_code = 408;
            result.status_message = "Request Timeout";
            return result;
        }

        //Convert the remaining duration into the timeval format use by SO_RCVTIMEO
        auto remaining_us = std::chrono::ceil<std::chrono::microseconds>(remaining).count();

        timeval timeout{};
        timeout.tv_sec = remaining_us / 1'000'000;
        timeout.tv_usec = remaining_us % 1'000'000;

        // Make this recv() wait only for the time remaining in the total deadline.
        if (setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == -1) {
            perror("setsockopt SO_RCVTIMEO");
            return result;
        }

        ssize_t bytes_received = recv(client_fd, buffer, sizeof(buffer), 0);

        if(bytes_received == -1){
            if(errno == EINTR) continue; //Retry becase the system call was interrupted

            if(errno == EAGAIN || errno == EWOULDBLOCK){ //Receive timeout expired
                result.status_code = 408;
                result.status_message = "Request Timeout";
                return result;
            }

            perror("recv");
            result.status_code = 400;
            result.status_message = "Bad Request";
            return result;
        }

        if(bytes_received == 0){
            //Client disconnected before completing the HTTP headers
            if(!request.empty()){
                result.status_code = 400;
                result.status_message = "Bad Request";
            }
            return result;
        }

        request.append(buffer, bytes_received);

        //Search for the end of the HTTP headers section
        header_end = request.find("\r\n\r\n");

        //Reject headers that exceed our configured size limit
        if(header_end == std::string::npos && request.size()>MAX_HEADER_SIZE){
            std::cerr << "HTTP headers exceed maximum allowed size\n";
            result.status_code = 431;
            result.status_message = "Request Header Fields Too Large";
            return result;
        }

        //Also reject if the header terminator itself is beyond the limit
        if(header_end != std::string::npos && header_end+4 > MAX_HEADER_SIZE){
            std::cerr << "HTTP headers exceed maximum allowed size\n";
            result.status_code = 431;
            result.status_message = "Request Header Fields Too Large";
            return result;
        }
    }

    //Phase-2: Determine expected request size
    size_t content_length = 0;

    if(!extractContentLength(request, header_end, content_length, result)){
        std::cerr << "Invalid or unsupported request framing\n";
        return result;
    }

    //Phase-3: Receive remaining body
    size_t body_start = header_end + 4;

    //Prevent integer overflow when calculating the expected request size
    if(content_length > request.max_size()-body_start){
        result.status_code = 400;
        result.status_message = "Bad Request";
        return result;
    }

    size_t expected_size = body_start + content_length;
    
    while (request.size() < expected_size){
        //Calculate how much time remains before the total request deadline
        auto remaining = request_deadline - std::chrono::steady_clock::now();

        if(remaining <= std::chrono::steady_clock::duration::zero()){
            result.status_code = 408;
            result.status_message = "Request Timeout";
            return result;
        }

        //Convert the remaining duration into the timeval format use by SO_RCVTIMEO
        auto remaining_us = std::chrono::ceil<std::chrono::microseconds>(remaining).count();

        timeval timeout{};
        timeout.tv_sec = remaining_us / 1'000'000;
        timeout.tv_usec = remaining_us % 1'000'000;

        // Make this recv() wait only for the time remaining in the total deadline.
        if (setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == -1) {
            perror("setsockopt SO_RCVTIMEO");
            return result;
        }

        ssize_t bytes_received = recv(client_fd, buffer, sizeof(buffer), 0);

        if(bytes_received == -1){
            if(errno == EINTR) continue; //Retry becase the system call was interrupted

            if(errno == EAGAIN || errno == EWOULDBLOCK){ //Receive timeout expired
                result.status_code = 408;
                result.status_message = "Request Timeout";
                return result;
            }

            perror("recv");
            result.status_code = 400;
            result.status_message = "Bad Request";
            return result;
        }

        if(bytes_received == 0){
            //Client disconnected before completing the HTTP headers
            if(!request.empty()){
                result.status_code = 400;
                result.status_message = "Bad Request";
            }
            return result;
        }

        request.append(buffer, bytes_received);
    }
    return result;
}

//RECEIVES METHOD, PATH & HANDLER
void Server::registerRoute(const std::string& method, const std::string& path, Router::Handler handler){
    router.registerRoute(method, path, handler); //Constructs the "GET/Hello" & the router stores the handler in the unordred_map
}

//SENDING THE RESPONSE TO THE CLIENT
bool Server::sendAll(int client_fd, const std::string& data){
    size_t total_sent = 0;

    while(total_sent < data.size()){
        ssize_t bytes_sent = send(client_fd, data.c_str() + total_sent, data.size() - total_sent, 0);

        if(bytes_sent == -1){
            if(errno == EINTR) continue; //Retry because send() was interrupted
            perror("send");
            return false; //Handle timeout or other socket errors
        }

        if(bytes_sent == 0) return false; //No progress

        total_sent += bytes_sent;
    }
    return true;
}

