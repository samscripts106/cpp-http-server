#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <signal.h>

#include <string>
#include <cstring>
#include <thread>
#include <chrono>
#include <vector>
#include <algorithm>

// Shared setup and cleanup for server integration tests
class ServerIntegrationTests : public ::testing::Test {
protected:
    pid_t server_pid = -1;

    // Start the actual HTTP server as a child process
    void SetUp() override {
        server_pid = fork();

        ASSERT_NE(server_pid, -1);

        if (server_pid == 0) {
            execl("./http_server", "http_server", nullptr);
            _exit(127);
        }

        // Wait until the server starts listening
        bool connected = false;

        for (int i = 0; i < 100; i++) {
            int fd = socket(AF_INET, SOCK_STREAM, 0);

            if (fd == -1) continue;

            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_port = htons(8080);
            inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

            if (connect(fd, reinterpret_cast<sockaddr*>(&address),
                        sizeof(address)) == 0) {
                connected = true;
                close(fd);
                break;
            }

            close(fd);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        ASSERT_TRUE(connected) << "HTTP server failed to start";
    }

    // Stop the server after each test
    void TearDown() override {
        if (server_pid > 0) {
            kill(server_pid, SIGTERM);
            waitpid(server_pid, nullptr, 0);
            server_pid = -1;
        }
    }

    // Send an HTTP request and receive the complete response
    std::string sendRequest(const std::string& request) {
        int client_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (client_fd == -1) return "";

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(8080);
        inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

        if (connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                    sizeof(address)) == -1) {
            close(client_fd);
            return "";
        }

        size_t total_sent = 0;

        while (total_sent < request.size()) {
            ssize_t sent = send(
                client_fd,
                request.data() + total_sent,
                request.size() - total_sent,
                0
            );

            if (sent <= 0) {
                close(client_fd);
                return "";
            }

            total_sent += sent;
        }

        // Read until the server closes the connection
        std::string response;
        char buffer[1024];

        while (true) {
            ssize_t received = recv(client_fd, buffer, sizeof(buffer), 0);

            if (received <= 0) break;

            response.append(buffer, received);
        }

        close(client_fd);
        return response;
    }

    // Send a request and receive exactly one HTTP response,
    // keeping the TCP connection open for subsequent requests.
    std::string sendAndReceiveResponse(
        int client_fd,
        const std::string& request
    ) {
        size_t total_sent = 0;

        while (total_sent < request.size()) {
            ssize_t sent = send(
                client_fd,
                request.data() + total_sent,
                request.size() - total_sent,
                0
            );

            if (sent <= 0) return "";
            total_sent += sent;
        }

        // Read the response headers one byte at a time
        // so we don't accidentally consume bytes from another response.
        std::string response;
        char c;

        while (response.find("\r\n\r\n") == std::string::npos) {
            ssize_t received = recv(client_fd, &c, 1, 0);

            if (received <= 0) return "";
            response += c;

            if (response.size() > 16384) return "";
        }

        // Extract Content-Length from the response headers
        size_t length_pos = response.find("Content-Length: ");

        if (length_pos == std::string::npos) return "";

        length_pos += std::string("Content-Length: ").size();

        size_t length_end = response.find("\r\n", length_pos);

        size_t content_length = std::stoul(
            response.substr(length_pos, length_end - length_pos)
        );

        // Read exactly the response body
        size_t body_start = response.size();

        while (response.size() - body_start < content_length) {
            char buffer[1024];

            ssize_t received = recv(
                client_fd,
                buffer,
                std::min(sizeof(buffer),
                    content_length - (response.size() - body_start)),
                0
            );

            if (received <= 0) return "";
            response.append(buffer, received);
        }

        return response;
    }


    // Sends a request and disconnects without waiting for the response
    void sendAndDisconnect(const std::string& request) {
        int client_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (client_fd == -1) return;

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(8080);
        inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

        if (connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                    sizeof(address)) == 0) {

            size_t total_sent = 0;

            while (total_sent < request.size()) {
                ssize_t sent = send(
                    client_fd,
                    request.data() + total_sent,
                    request.size() - total_sent,
                    0
                );

                if (sent <= 0) break;
                total_sent += sent;
            }
        }

        close(client_fd);
    }
};

// Test 1: Verify GET / returns the welcome message
TEST_F(ServerIntegrationTests, HandlesGetRootRoute) {
    std::string response = sendRequest(
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Welcome to my C++ server!"), std::string::npos);
}

// Test 2: Verify GET /hello returns the hello message
TEST_F(ServerIntegrationTests, HandlesGetHelloRoute) {
    std::string response = sendRequest(
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);
}

// Test 3: Verify POST /hello receives and echoes the request body
TEST_F(ServerIntegrationTests, HandlesPostHelloRoute) {
    std::string response = sendRequest(
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 5\r\n"
        "Connection: close\r\n"
        "\r\n"
        "Hello"
    );

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Received: Hello"), std::string::npos);
}

// Test 4: Verify that an unknown route returns 404 Not Found
TEST_F(ServerIntegrationTests, Returns404ForUnknownRoute) {
    std::string response = sendRequest(
        "GET /unknown HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("404 Not Found"), std::string::npos);
}

// Test 5: Verify that an unsupported HTTP method returns 405 Method Not Allowed
TEST_F(ServerIntegrationTests, Returns405ForUnsupportedMethod) {
    std::string response = sendRequest(
        "PUT /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("405 Method Not Allowed"), std::string::npos);
}

// Test 6: Verify that a malformed HTTP request returns 400 Bad Request
TEST_F(ServerIntegrationTests, Returns400ForMalformedRequest) {
    std::string response = sendRequest(
        "GET / HTTP/1.1 EXTRA\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("400 Bad Request"), std::string::npos);
}

// Test 7: Verify that an oversized request body returns 413 Content Too Large
TEST_F(ServerIntegrationTests, Returns413ForOversizedBody) {
    std::string response = sendRequest(
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 1048577\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("413 Content Too Large"), std::string::npos);
}

// Test 8: Verify that Transfer-Encoding returns 501 Not Implemented
// Test 8: Verify that the server accepts chunked request bodies
TEST_F(ServerIntegrationTests, AcceptsChunkedTransferEncoding) {
    std::string response = sendRequest(
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Connection: close\r\n"
        "\r\n"
        "5\r\n"
        "Hello\r\n"
        "0\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Received: Hello"), std::string::npos);
}

// Test 9: Verify the server survives a client disconnect during headers
TEST_F(ServerIntegrationTests, HandlesIncompleteHeaderDisconnect) {
    sendAndDisconnect(
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
    );

    std::string response = sendRequest(
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);
}

// Test 10: Verify the server survives a client disconnect during the body
TEST_F(ServerIntegrationTests, HandlesIncompleteBodyDisconnect) {
    sendAndDisconnect(
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 10\r\n"
        "\r\n"
        "Hello"
    );

    std::string response = sendRequest(
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);
}

// Test 11: Verify the server survives a client disconnect before receiving the response
TEST_F(ServerIntegrationTests, HandlesDisconnectBeforeResponse) {
    sendAndDisconnect(
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    std::string response = sendRequest(
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Welcome to my C++ server!"), std::string::npos);
}

// Test 12: Verify the server handles multiple sequential connections
TEST_F(ServerIntegrationTests, HandlesSequentialConnections) {
    std::string first_response = sendRequest(
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    std::string second_response = sendRequest(
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(first_response.find("Hello there!"), std::string::npos);
    EXPECT_NE(second_response.find("Welcome to my C++ server!"), std::string::npos);
}

// Test 13: Verify that one slow client does not block another client
TEST_F(ServerIntegrationTests, HandlesConcurrentClients) {

    // Connect a client that sends an incomplete HTTP header
    int slow_client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(slow_client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(slow_client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Send an incomplete request so its worker remains occupied
    std::string incomplete_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n";

    ASSERT_EQ(
        send(slow_client_fd, incomplete_request.data(),
             incomplete_request.size(), 0),
        static_cast<ssize_t>(incomplete_request.size())
    );

    // Give the server time to accept and assign the slow connection
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // A second client should still receive its response
    std::string response = sendRequest(
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    close(slow_client_fd);

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Welcome to my C++ server!"), std::string::npos);
}

// Test 14: Verify that the server returns 503 when the task queue is full
TEST_F(ServerIntegrationTests, Returns503WhenTaskQueueIsFull) {

    std::vector<int> client_fds;

    auto connectClient = []() -> int {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd == -1) return -1;

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(8080);
        inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

        if (connect(fd, reinterpret_cast<sockaddr*>(&address),
                    sizeof(address)) == -1) {
            close(fd);
            return -1;
        }

        return fd;
    };

    // Occupy all four worker threads with incomplete requests
    for (int i = 0; i < 4; i++) {
        int fd = connectClient();
        ASSERT_NE(fd, -1);

        client_fds.push_back(fd);

        std::string request =
            "GET /hello HTTP/1.1\r\n"
            "Host: localhost\r\n";

        ASSERT_EQ(send(fd, request.data(), request.size(), 0),
                  static_cast<ssize_t>(request.size()));
    }

    // Allow the server to assign these connections to workers
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // Fill all 100 pending queue slots
    for (int i = 0; i < 100; i++) {
        int fd = connectClient();
        ASSERT_NE(fd, -1);
        client_fds.push_back(fd);
    }

    // Allow the server to accept and enqueue the connections
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // The next connection should be rejected
    int rejected_fd = connectClient();
    ASSERT_NE(rejected_fd, -1);

    std::string response;
    char buffer[1024];

    while (true) {
        ssize_t received = recv(rejected_fd, buffer, sizeof(buffer), 0);
        if (received <= 0) break;
        response.append(buffer, received);
    }

    close(rejected_fd);

    // Release all occupied workers and queued connections
    for (int fd : client_fds) {
        close(fd);
    }

    EXPECT_NE(response.find("503 Service Unavailable"), std::string::npos);
}

// Test 15: Verify the server shuts down gracefully
TEST_F(ServerIntegrationTests, GracefulShutdown) {
    ASSERT_GT(server_pid, 0);

    ASSERT_EQ(kill(server_pid, SIGTERM), 0);

    int status = 0;
    bool exited = false;

    // Wait up to 2 seconds for graceful shutdown
    for (int i = 0; i < 40; i++) {
        pid_t result = waitpid(server_pid, &status, WNOHANG);

        if (result == server_pid) {
            exited = true;
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    if (!exited) {
        kill(server_pid, SIGKILL);
        waitpid(server_pid, nullptr, 0);
    }

    server_pid = -1;

    ASSERT_TRUE(exited) << "Server did not shut down within 2 seconds";
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
}


// Test 16: Verify multiple requests work on the same TCP connection
TEST_F(ServerIntegrationTests, MultipleRequestsOnSameConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // First request: HTTP/1.1 keeps the connection alive by default.
    std::string first_response = sendAndReceiveResponse(
        client_fd,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    // Second request: explicitly close the connection afterwards.
    std::string second_response = sendAndReceiveResponse(
        client_fd,
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    close(client_fd);

    EXPECT_NE(first_response.find("200 OK"), std::string::npos);
    EXPECT_NE(first_response.find("Hello there!"), std::string::npos);
    EXPECT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    EXPECT_NE(second_response.find("200 OK"), std::string::npos);
    EXPECT_NE(second_response.find("Welcome to my C++ server!"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
}


// Test 17: Verify pipelined requests on the same TCP connection
TEST_F(ServerIntegrationTests, HandlesPipelinedRequests) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Send both requests together, without waiting for either response.
    std::string requests =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    size_t total_sent = 0;

    while (total_sent < requests.size()) {
        ssize_t sent = send(
            client_fd,
            requests.data() + total_sent,
            requests.size() - total_sent,
            0
        );

        ASSERT_GT(sent, 0);
        total_sent += sent;
    }

    // Read exactly one HTTP response without consuming the next.
    auto receiveResponse = [](int fd) -> std::string {
        std::string response;
        char c;

        // Read response headers.
        while (response.find("\r\n\r\n") == std::string::npos) {
            ssize_t received = recv(fd, &c, 1, 0);

            if (received <= 0) return "";
            response += c;

            if (response.size() > 16384) return "";
        }

        // Extract Content-Length.
        size_t length_pos = response.find("Content-Length: ");

        if (length_pos == std::string::npos) return "";

        length_pos += std::string("Content-Length: ").size();

        size_t length_end = response.find("\r\n", length_pos);

        size_t content_length = std::stoul(
            response.substr(length_pos, length_end - length_pos)
        );

        // Read exactly the response body.
        size_t body_start = response.size();

        while (response.size() - body_start < content_length) {
            char buffer[1024];

            ssize_t received = recv(
                fd,
                buffer,
                std::min(sizeof(buffer),
                    content_length - (response.size() - body_start)),
                0
            );

            if (received <= 0) return "";
            response.append(buffer, received);
        }

        return response;
    };

    std::string first_response = receiveResponse(client_fd);
    std::string second_response = receiveResponse(client_fd);

    close(client_fd);

    EXPECT_NE(first_response.find("200 OK"), std::string::npos);
    EXPECT_NE(first_response.find("Hello there!"), std::string::npos);
    EXPECT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    EXPECT_NE(second_response.find("200 OK"), std::string::npos);
    EXPECT_NE(second_response.find("Welcome to my C++ server!"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
}


// Test 18: Verify the server closes the connection when explicitly requested
TEST_F(ServerIntegrationTests, ClosesConnectionWhenRequested) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Explicitly request connection closure.
    std::string request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    size_t total_sent = 0;

    while (total_sent < request.size()) {
        ssize_t sent = send(
            client_fd,
            request.data() + total_sent,
            request.size() - total_sent,
            0
        );

        ASSERT_GT(sent, 0);
        total_sent += sent;
    }

    // Receive the response.
    std::string response;
    char buffer[1024];

    while (true) {
        ssize_t received = recv(client_fd, buffer, sizeof(buffer), 0);

        if (received <= 0) break;

        response.append(buffer, received);
    }

    close(client_fd);

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);
    EXPECT_NE(response.find("Connection: close"), std::string::npos);
}


// Test 19: Verify "close" is respected among multiple Connection tokens
TEST_F(ServerIntegrationTests, ClosesConnectionWithMultipleConnectionTokens) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    std::string request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: keep-alive, close\r\n"
        "\r\n";

    size_t total_sent = 0;

    while (total_sent < request.size()) {
        ssize_t sent = send(
            client_fd,
            request.data() + total_sent,
            request.size() - total_sent,
            0
        );

        ASSERT_GT(sent, 0);
        total_sent += sent;
    }

    // Receive until the server closes the connection.
    std::string response;
    char buffer[1024];

    while (true) {
        ssize_t received = recv(client_fd, buffer, sizeof(buffer), 0);

        if (received <= 0) break;

        response.append(buffer, received);
    }

    close(client_fd);

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);
    EXPECT_NE(response.find("Connection: close"), std::string::npos);
}


// Test 20: Verify "close" takes priority regardless of token order
TEST_F(ServerIntegrationTests, ClosesConnectionWhenCloseTokenComesFirst) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    std::string request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close, keep-alive\r\n"
        "\r\n";

    size_t total_sent = 0;

    while (total_sent < request.size()) {
        ssize_t sent = send(
            client_fd,
            request.data() + total_sent,
            request.size() - total_sent,
            0
        );

        ASSERT_GT(sent, 0);
        total_sent += sent;
    }

    // Receive until the server closes the connection.
    std::string response;
    char buffer[1024];

    while (true) {
        ssize_t received = recv(client_fd, buffer, sizeof(buffer), 0);

        if (received <= 0) break;

        response.append(buffer, received);
    }

    close(client_fd);

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);
    EXPECT_NE(response.find("Connection: close"), std::string::npos);
}


 // Test 21: Verify idle keep-alive connections are closed after timeout
TEST_F(ServerIntegrationTests, ClosesIdleKeepAliveConnectionAfterTimeout) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    // Allow slightly more than the server's 10-second timeout.
    timeval timeout{};
    timeout.tv_sec = 12;

    ASSERT_EQ(
        setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)),
        0
    );

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Send a request that keeps the connection alive.
    std::string response = sendAndReceiveResponse(
        client_fd,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(response.find("200 OK"), std::string::npos);
    ASSERT_NE(response.find("Connection: keep-alive"), std::string::npos);

    // Wait for the server to close the idle connection.
    char buffer;
    ssize_t received = recv(client_fd, &buffer, 1, 0);

    EXPECT_EQ(received, 0);

    close(client_fd);
}

// Test 22: Return 408 when the second request on a keep-alive connection is incomplete
TEST_F(ServerIntegrationTests, Returns408ForIncompleteSecondRequestOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    // Allow slightly more than the server's 10-second request timeout.
    timeval timeout{};
    timeout.tv_sec = 12;

    ASSERT_EQ(
        setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)),
        0
    );

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // First request is complete and should keep the connection alive.
    std::string first_response = sendAndReceiveResponse(
        client_fd,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Start a second request, but deliberately omit the final CRLF.
    std::string incomplete_request =
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n";

    ASSERT_EQ(
        send(client_fd, incomplete_request.c_str(),
             incomplete_request.size(), 0),
        static_cast<ssize_t>(incomplete_request.size())
    );

    // The server should return 408 and then close the connection.
    std::string second_response;
    char buffer[1024];

    while (true) {
        ssize_t bytes_received = recv(client_fd, buffer, sizeof(buffer), 0);

        if (bytes_received <= 0) {
            break;
        }

        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("408 Request Timeout"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);

    close(client_fd);
}

// Test 23: Handle client disconnect between keep-alive requests
TEST_F(ServerIntegrationTests, HandlesClientDisconnectBetweenKeepAliveRequests) {
    // First client connects.
    int first_client = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(first_client, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(first_client, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Send a request that keeps the connection alive.
    std::string first_response = sendAndReceiveResponse(
        first_client,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Disconnect without sending another request.
    close(first_client);

    // A second client should still be able to use the server.
    int second_client = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(second_client, -1);

    ASSERT_EQ(
        connect(second_client, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    std::string second_response = sendAndReceiveResponse(
        second_client,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(second_response.find("200 OK"), std::string::npos);
    EXPECT_NE(second_response.find("Hello there!"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);

    close(second_client);
}

// Test 24: Handle multiple sequential requests on one keep-alive connection
TEST_F(ServerIntegrationTests, HandlesMultipleSequentialKeepAliveRequests) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Request 1: Keep the connection alive.
    std::string response1 = sendAndReceiveResponse(
        client_fd,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(response1.find("200 OK"), std::string::npos);
    ASSERT_NE(response1.find("Hello there!"), std::string::npos);
    ASSERT_NE(response1.find("Connection: keep-alive"), std::string::npos);

    // Request 2: Keep the connection alive again.
    std::string response2 = sendAndReceiveResponse(
        client_fd,
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(response2.find("200 OK"), std::string::npos);
    ASSERT_NE(response2.find("Welcome to my C++ server!"), std::string::npos);
    ASSERT_NE(response2.find("Connection: keep-alive"), std::string::npos);

    // Request 3: Explicitly close the connection.
    std::string response3 = sendAndReceiveResponse(
        client_fd,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response3.find("200 OK"), std::string::npos);
    EXPECT_NE(response3.find("Hello there!"), std::string::npos);
    EXPECT_NE(response3.find("Connection: close"), std::string::npos);

    // Verify that the server closed the connection.
    char buffer;
    EXPECT_EQ(recv(client_fd, &buffer, 1, 0), 0);

    close(client_fd);
}

// Test 25: Handle repeated client disconnects without affecting the server
TEST_F(ServerIntegrationTests, HandlesRepeatedClientDisconnects) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    // Repeatedly connect, send a request, receive the response,
    // and disconnect without sending another request.
    for (int i = 0; i < 10; ++i) {
        int client_fd = socket(AF_INET, SOCK_STREAM, 0);
        ASSERT_NE(client_fd, -1);

        ASSERT_EQ(
            connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                    sizeof(address)),
            0
        );

        std::string response = sendAndReceiveResponse(
            client_fd,
            "GET /hello HTTP/1.1\r\n"
            "Host: localhost\r\n"
            "\r\n"
        );

        EXPECT_NE(response.find("200 OK"), std::string::npos);
        EXPECT_NE(response.find("Connection: keep-alive"), std::string::npos);

        // Disconnect while the server is waiting for the next request.
        close(client_fd);
    }

    // Verify that the server remains responsive after all disconnects.
    int final_client = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(final_client, -1);

    ASSERT_EQ(
        connect(final_client, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    std::string final_response = sendAndReceiveResponse(
        final_client,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(final_response.find("200 OK"), std::string::npos);
    EXPECT_NE(final_response.find("Hello there!"), std::string::npos);
    EXPECT_NE(final_response.find("Connection: close"), std::string::npos);

    close(final_client);
}

// Test 26: Handle client disconnect during response transmission
TEST_F(ServerIntegrationTests, HandlesClientDisconnectDuringResponseTransmission) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Send a valid request.
    std::string request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, request.c_str(), request.size(), 0),
        static_cast<ssize_t>(request.size())
    );

    // Immediately close without reading the response.
    // A reset makes the server's subsequent send more likely to fail.
    linger reset_connection{};
    reset_connection.l_onoff = 1;
    reset_connection.l_linger = 0;

    ASSERT_EQ(
        setsockopt(client_fd, SOL_SOCKET, SO_LINGER,
                   &reset_connection, sizeof(reset_connection)),
        0
    );

    close(client_fd);

    // Give the server a moment to process the disconnect.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // Verify that the server is still responsive.
    int second_client = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(second_client, -1);

    ASSERT_EQ(
        connect(second_client, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    std::string response = sendAndReceiveResponse(
        second_client,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);

    close(second_client);
}

// Test 27: Handle concurrent keep-alive connections independently
TEST_F(ServerIntegrationTests, HandlesConcurrentKeepAliveConnections) {
    constexpr int CLIENT_COUNT = 5;

    std::vector<std::thread> clients;
    std::vector<int> results(CLIENT_COUNT, 0);

    for (int i = 0; i < CLIENT_COUNT; ++i) {
        clients.emplace_back([this, i, &results]() {
            int client_fd = socket(AF_INET, SOCK_STREAM, 0);

            if (client_fd == -1) return;

            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_port = htons(8080);
            inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

            if (connect(client_fd,
                        reinterpret_cast<sockaddr*>(&address),
                        sizeof(address)) == -1) {
                close(client_fd);
                return;
            }

            // First request: keep connection alive.
            std::string response1 = sendAndReceiveResponse(
                client_fd,
                "GET /hello HTTP/1.1\r\n"
                "Host: localhost\r\n"
                "\r\n"
            );

            bool first_ok =
                response1.find("200 OK") != std::string::npos &&
                response1.find("Hello there!") != std::string::npos &&
                response1.find("Connection: keep-alive") != std::string::npos;

            // Second request: close this client's connection.
            std::string response2 = sendAndReceiveResponse(
                client_fd,
                "GET / HTTP/1.1\r\n"
                "Host: localhost\r\n"
                "Connection: close\r\n"
                "\r\n"
            );

            bool second_ok =
                response2.find("200 OK") != std::string::npos &&
                response2.find("Welcome to my C++ server!") != std::string::npos &&
                response2.find("Connection: close") != std::string::npos;

            results[i] = first_ok && second_ok;

            close(client_fd);
        });
    }

    for (auto& client : clients) {
        client.join();
    }

    for (bool result : results) {
        EXPECT_TRUE(result);
    }
}

// Test 28: Ensure idle keep-alive connections don't block other clients
TEST_F(ServerIntegrationTests, IdleKeepAliveConnectionDoesNotBlockOtherClients) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    // Client A connects and sends a request.
    int first_client = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(first_client, -1);

    ASSERT_EQ(
        connect(first_client, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    std::string first_response = sendAndReceiveResponse(
        first_client,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Client A is now idle, keeping its connection open.

    // Client B connects while Client A is idle.
    int second_client = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(second_client, -1);

    timeval timeout{};
    timeout.tv_sec = 3;

    ASSERT_EQ(
        setsockopt(second_client, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)),
        0
    );

    ASSERT_EQ(
        connect(second_client, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    auto start = std::chrono::steady_clock::now();

    std::string second_response = sendAndReceiveResponse(
        second_client,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    auto elapsed = std::chrono::steady_clock::now() - start;

    EXPECT_NE(second_response.find("200 OK"), std::string::npos);
    EXPECT_NE(second_response.find("Hello there!"), std::string::npos);

    // Client B should not have to wait for Client A's 10-second timeout.
    EXPECT_LT(
        std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(),
        2000
    );

    close(second_client);

    // Release Client A.
    close(first_client);
}

// Test 29: Accept another request before the keep-alive idle timeout
TEST_F(ServerIntegrationTests, HandlesRequestAfterShortIdlePeriod) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    timeval timeout{};
    timeout.tv_sec = 5;

    ASSERT_EQ(
        setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)),
        0
    );

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // First request.
    std::string response1 = sendAndReceiveResponse(
        client_fd,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(response1.find("200 OK"), std::string::npos);
    ASSERT_NE(response1.find("Connection: keep-alive"), std::string::npos);

    // Keep the connection idle briefly.
    std::this_thread::sleep_for(std::chrono::seconds(1));

    // Second request arrives before the 10-second timeout.
    std::string response2 = sendAndReceiveResponse(
        client_fd,
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response2.find("200 OK"), std::string::npos);
    EXPECT_NE(response2.find("Welcome to my C++ server!"), std::string::npos);
    EXPECT_NE(response2.find("Connection: close"), std::string::npos);

    close(client_fd);
}

// Test 30: Reset keep-alive timeout after every successful request
TEST_F(ServerIntegrationTests, ResetsKeepAliveTimeoutAfterEachRequest) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    timeval timeout{};
    timeout.tv_sec = 5;

    ASSERT_EQ(
        setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)),
        0
    );

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Request 1.
    std::string response1 = sendAndReceiveResponse(
        client_fd,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(response1.find("200 OK"), std::string::npos);

    std::this_thread::sleep_for(std::chrono::seconds(6));

    // Request 2.
    std::string response2 = sendAndReceiveResponse(
        client_fd,
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n"
    );

    ASSERT_NE(response2.find("200 OK"), std::string::npos);

    std::this_thread::sleep_for(std::chrono::seconds(6));

    // Request 3 closes the connection.
    std::string response3 = sendAndReceiveResponse(
        client_fd,
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n"
    );

    EXPECT_NE(response3.find("200 OK"), std::string::npos);
    EXPECT_NE(response3.find("Connection: close"), std::string::npos);

    close(client_fd);
}

// Test 31: Verifies that the server returns 408 when a client sends
// an incomplete request body over an existing keep-alive connection.
TEST_F(ServerIntegrationTests, Returns408ForIncompleteBodyOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    // Allow enough time for the server's 10-second timeout.
    timeval timeout{};
    timeout.tv_sec = 12;
    timeout.tv_usec = 0;

    ASSERT_EQ(
        setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO,
                   &timeout, sizeof(timeout)),
        0
    );

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: complete GET request.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    EXPECT_NE(first_response.find("200 OK"), std::string::npos);
    EXPECT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: declares 20 bytes but sends only 2.
    std::string incomplete_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 20\r\n"
        "\r\n"
        "Hi";

    ASSERT_EQ(
        send(client_fd, incomplete_request.c_str(), incomplete_request.size(), 0),
        static_cast<ssize_t>(incomplete_request.size())
    );

    // Wait for the server's 408 response and connection closure.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("408 Request Timeout"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);

    close(client_fd);
}

// Test 32: Verifies that a client disconnecting during an incomplete request
// body on a keep-alive connection does not affect other client connections.
TEST_F(ServerIntegrationTests, HandlesClientDisconnectDuringIncompleteBody) {
    // Connect the first client.
    int first_client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(first_client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(first_client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // Send a complete request and establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(first_client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Send an incomplete POST request body.
    std::string incomplete_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 20\r\n"
        "\r\n"
        "Hi";

    ASSERT_EQ(
        send(first_client_fd, incomplete_request.c_str(),
             incomplete_request.size(), 0),
        static_cast<ssize_t>(incomplete_request.size())
    );

    // Disconnect before sending the remaining body bytes.
    close(first_client_fd);

    // A second client should still be able to communicate with the server.
    int second_client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(second_client_fd, -1);

    ASSERT_EQ(
        connect(second_client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    std::string second_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    std::string second_response =
        sendAndReceiveResponse(second_client_fd, second_request);

    EXPECT_NE(second_response.find("200 OK"), std::string::npos);

    close(second_client_fd);
}

// Test 33: Verifies that multiple clients with incomplete request bodies
// do not prevent the server from handling another client's request.
TEST_F(ServerIntegrationTests, HandlesConcurrentIncompleteRequests) {
    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    // Connect two clients and send incomplete POST requests.
    int first_client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(first_client_fd, -1);

    ASSERT_EQ(
        connect(first_client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    int second_client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(second_client_fd, -1);

    ASSERT_EQ(
        connect(second_client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // Both clients declare 20 bytes but send only 2 bytes.
    std::string incomplete_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 20\r\n"
        "\r\n"
        "Hi";

    ASSERT_EQ(
        send(first_client_fd, incomplete_request.c_str(),
              incomplete_request.size(), 0),
        static_cast<ssize_t>(incomplete_request.size())
    );

    ASSERT_EQ(
        send(second_client_fd, incomplete_request.c_str(),
              incomplete_request.size(), 0),
        static_cast<ssize_t>(incomplete_request.size())
    );

    // Give the server time to begin processing both incomplete requests.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    // A third client should still receive a successful response.
    int third_client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(third_client_fd, -1);

    ASSERT_EQ(
        connect(third_client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    std::string valid_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    std::string response =
        sendAndReceiveResponse(third_client_fd, valid_request);

    EXPECT_NE(response.find("200 OK"), std::string::npos);

    // Close the incomplete connections.
    close(first_client_fd);
    close(second_client_fd);
    close(third_client_fd);
}

// Test 34: Verifies that a malformed second request on a keep-alive
// connection receives 400 Bad Request and the connection is closed.
TEST_F(ServerIntegrationTests, Returns400ForMalformedSecondRequestOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: contains a malformed header without a colon.
    std::string malformed_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "InvalidHeader\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, malformed_request.c_str(),
             malformed_request.size(), 0),
        static_cast<ssize_t>(malformed_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 35: Verifies that an oversized second request body on a keep-alive
// connection receives 413 Content Too Large and closes the connection.
TEST_F(ServerIntegrationTests, Returns413ForOversizedSecondRequestBodyOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: declare a body larger than the 1 MB server limit.
    std::string oversized_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 1048577\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, oversized_request.c_str(),
             oversized_request.size(), 0),
        static_cast<ssize_t>(oversized_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("413 Content Too Large"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 36: Verifies that unsupported Transfer-Encoding on a second
// keep-alive request returns 501 and closes the connection.
// Test 36: Verifies chunked request bodies work on keep-alive connections.
TEST_F(ServerIntegrationTests, AcceptsChunkedTransferEncodingOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    std::string second_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Connection: close\r\n"
        "\r\n"
        "5\r\n"
        "Hello\r\n"
        "0\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("200 OK"), std::string::npos);
    EXPECT_NE(second_response.find("Received: Hello"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 37: Verifies that duplicate Content-Length headers on a second
// keep-alive request return 400 and close the connection.
TEST_F(ServerIntegrationTests, Returns400ForDuplicateContentLengthOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: include duplicate Content-Length headers.
    std::string second_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 5\r\n"
        "Content-Length: 5\r\n"
        "\r\n"
        "hello";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 38: Verifies that an invalid Content-Length on a second
// keep-alive request returns 400 and closes the connection.
TEST_F(ServerIntegrationTests, Returns400ForInvalidContentLengthOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: provide a non-numeric Content-Length value.
    std::string second_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: abc\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 39: Verifies that an empty Content-Length on a second
// keep-alive request returns 400 and closes the connection.
TEST_F(ServerIntegrationTests, Returns400ForEmptyContentLengthOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: provide an empty Content-Length value.
    std::string second_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length:\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 40: Verifies that a negative Content-Length on a second
// keep-alive request returns 400 and closes the connection.
TEST_F(ServerIntegrationTests, Returns400ForNegativeContentLengthOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: provide a negative Content-Length value.
    std::string second_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: -5\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 41: Verifies that whitespace before a header colon on a second
// keep-alive request returns 400 and closes the connection.
TEST_F(ServerIntegrationTests, Returns400ForWhitespaceBeforeHeaderColonOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: put whitespace before the Content-Length colon.
    std::string second_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length : 5\r\n"
        "\r\n"
        "hello";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 42: Verifies that an invalid control character in a header value
// on a second keep-alive request returns 400 and closes the connection.
TEST_F(ServerIntegrationTests, Returns400ForInvalidHeaderValueOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: include an invalid control character in a header value.
    std::string second_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "X-Test: invalid";
    second_request += '\x01';
    second_request +=
        "value\r\n"
        "Content-Length: 0\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 43: Verifies that a missing Host header on a second
// keep-alive request returns 400 and closes the connection.
TEST_F(ServerIntegrationTests, Returns400ForMissingHostHeaderOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: omit the required Host header.
    std::string second_request =
        "GET /hello HTTP/1.1\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 44: Verifies that an unsupported HTTP version on a second
// keep-alive request returns 400 and closes the connection.
TEST_F(ServerIntegrationTests, Returns400ForUnsupportedHttpVersionOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: use an unsupported HTTP version.
    std::string second_request =
        "GET /hello HTTP/2.0\r\n"
        "Host: localhost\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("400 Bad Request"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 45: Verifies that an unsupported method on a second
// keep-alive request returns 405 and closes the connection.
TEST_F(ServerIntegrationTests, Returns405ForUnsupportedMethodOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: use an unsupported HTTP method.
    std::string second_request =
        "DELETE /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("405 Method Not Allowed"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 46: Verifies that a 404 response does not close a keep-alive
// connection and that a subsequent valid request succeeds.
TEST_F(ServerIntegrationTests, KeepsConnectionAliveAfter404Response) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: request a route that does not exist.
    std::string second_request =
        "GET /does-not-exist HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string second_response =
        sendAndReceiveResponse(client_fd, second_request);

    ASSERT_NE(second_response.find("404 Not Found"), std::string::npos);
    ASSERT_NE(second_response.find("Connection: keep-alive"), std::string::npos);

    // Third request: verify that the same connection still works.
    std::string third_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string third_response =
        sendAndReceiveResponse(client_fd, third_request);

    EXPECT_NE(third_response.find("200 OK"), std::string::npos);
    EXPECT_NE(third_response.find("Hello there!"), std::string::npos);
    EXPECT_NE(third_response.find("Connection: keep-alive"), std::string::npos);

    close(client_fd);
}

// Test 47: Verifies that Connection: close on a second keep-alive
// request causes the server to close the connection after responding.
TEST_F(ServerIntegrationTests, ClosesKeepAliveConnectionWhenSecondRequestRequestsClose) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: explicitly ask the server to close the connection.
    std::string second_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(second_response.find("200 OK"), std::string::npos);
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    EXPECT_NE(second_response.find("Hello there!"), std::string::npos);
    EXPECT_EQ(bytes_received, 0);

    close(client_fd);
}

// Test 48: Verifies that oversized headers on a second keep-alive
// request return 431 and close the connection.
TEST_F(ServerIntegrationTests, Returns431ForOversizedHeadersOnKeepAliveConnection) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: establish a keep-alive connection.
    std::string first_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_response =
        sendAndReceiveResponse(client_fd, first_request);

    ASSERT_NE(first_response.find("200 OK"), std::string::npos);
    ASSERT_NE(first_response.find("Connection: keep-alive"), std::string::npos);

    // Second request: create a header block larger than the 16 KB limit.
    std::string second_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "X-Fill: " + std::string(17 * 1024, 'A') + "\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, second_request.c_str(),
             second_request.size(), 0),
        static_cast<ssize_t>(second_request.size())
    );

    // Read the error response until the server closes the connection.
    std::string second_response;
    char buffer[1024];
    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        second_response.append(buffer, bytes_received);
    }

    EXPECT_NE(
        second_response.find("431 Request Header Fields Too Large"),
        std::string::npos
    );
    EXPECT_NE(second_response.find("Connection: close"), std::string::npos);
    // Closing with unread request data may produce ECONNRESET instead of EOF.
    EXPECT_TRUE(
        bytes_received == 0 ||
        (bytes_received == -1 && errno == ECONNRESET)
    );

    close(client_fd);
}

// Test 49: Verifies that headers exactly at the 16 KB limit are accepted.
TEST_F(ServerIntegrationTests, AcceptsHeadersAtMaximumAllowedSize) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // Calculate the padding needed to make the complete header block 16 KB.
    const size_t max_header_size = 16 * 1024;

    std::string request_start =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "X-Fill: ";

    std::string request_end = "\r\n\r\n";

    size_t padding_size =
        max_header_size - request_start.size() - request_end.size();

    std::string request =
        request_start + std::string(padding_size, 'A') + request_end;

    ASSERT_EQ(request.size(), max_header_size);

    // Send the complete request.
    size_t total_sent = 0;

    while (total_sent < request.size()) {
        ssize_t bytes_sent = send(
            client_fd,
            request.c_str() + total_sent,
            request.size() - total_sent,
            0
        );

        ASSERT_GT(bytes_sent, 0);
        total_sent += static_cast<size_t>(bytes_sent);
    }

    // Receive the server response.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;
    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);

        // We only need the first complete HTTP response.
        if (response.find("\r\n\r\n") != std::string::npos) {
            break;
        }
    }

    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);

    close(client_fd);
}

// Test 50: Verifies that headers exceeding the 16 KB limit by one byte are rejected.
TEST_F(ServerIntegrationTests, RejectsHeadersOneByteOverMaximumSize) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    const size_t max_header_size = 16 * 1024;

    std::string request_start =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "X-Fill: ";

    std::string request_end = "\r\n\r\n";

    // Make the complete header block exactly one byte larger than the limit.
    size_t padding_size =
        max_header_size + 1 - request_start.size() - request_end.size();

    std::string request =
        request_start + std::string(padding_size, 'A') + request_end;

    ASSERT_EQ(request.size(), max_header_size + 1);

    // Send the oversized request.
    size_t total_sent = 0;

    while (total_sent < request.size()) {
        ssize_t bytes_sent = send(
            client_fd,
            request.c_str() + total_sent,
            request.size() - total_sent,
            0
        );

        ASSERT_GT(bytes_sent, 0);
        total_sent += static_cast<size_t>(bytes_sent);
    }

    // Receive the server response.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;
    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);

        if (response.find("\r\n\r\n") != std::string::npos) {
            break;
        }
    }

    EXPECT_NE(response.find("431"), std::string::npos);
    EXPECT_NE(
        response.find("Request Header Fields Too Large"),
        std::string::npos
    );

    close(client_fd);
}

// Test 51: Verifies that a request body exactly at the 1 MB limit is accepted.
TEST_F(ServerIntegrationTests, AcceptsBodyAtMaximumAllowedSize) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    const size_t max_body_size = 1024 * 1024;

    // Construct a POST request with a body exactly 1 MB in size.
    std::string body(max_body_size, 'A');

    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n"
        "\r\n" + body;

    // Send the complete request, handling partial sends.
    size_t total_sent = 0;

    while (total_sent < request.size()) {
        ssize_t bytes_sent = send(
            client_fd,
            request.c_str() + total_sent,
            request.size() - total_sent,
            0
        );

        ASSERT_GT(bytes_sent, 0);
        total_sent += static_cast<size_t>(bytes_sent);
    }

    // Read the response headers.
    std::string response;
    char buffer[1024];

    while (response.find("\r\n\r\n") == std::string::npos) {
        ssize_t bytes_received = recv(
            client_fd,
            buffer,
            sizeof(buffer),
            0
        );

        ASSERT_GT(bytes_received, 0);
        response.append(buffer, bytes_received);
    }

    EXPECT_NE(response.find("200 OK"), std::string::npos);

    close(client_fd);
}

// Test 52: Verifies that a body exceeding the 1 MB limit by one byte is rejected.
TEST_F(ServerIntegrationTests, RejectsBodyOneByteOverMaximumSize) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    const size_t oversized_body_size = 1024 * 1024 + 1;

    // The server should reject this from Content-Length alone.
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: " + std::to_string(oversized_body_size) + "\r\n"
        "\r\n";

    ASSERT_GT(
        send(client_fd, request.c_str(), request.size(), 0),
        0
    );

    // Receive the error response.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;
    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);

        if (response.find("\r\n\r\n") != std::string::npos) {
            break;
        }
    }

    EXPECT_NE(response.find("413 Content Too Large"), std::string::npos);

    close(client_fd);
}

// Test 53: Verifies that a pipelined request following a POST body is handled correctly.
TEST_F(ServerIntegrationTests, HandlesPipelinedRequestsWithRequestBody) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: POST with a five-byte body.
    std::string first_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 5\r\n"
        "\r\n"
        "Hello";

    // Second request: GET, asking the server to close afterwards.
    std::string second_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    // Send both requests together to simulate HTTP pipelining.
    std::string combined_request = first_request + second_request;

    size_t total_sent = 0;

    while (total_sent < combined_request.size()) {
        ssize_t bytes_sent = send(
            client_fd,
            combined_request.c_str() + total_sent,
            combined_request.size() - total_sent,
            0
        );

        ASSERT_GT(bytes_sent, 0);
        total_sent += static_cast<size_t>(bytes_sent);
    }

    // Read until the server closes the connection after the second response.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);
    }

    EXPECT_EQ(bytes_received, 0);

    // Both requests should receive successful responses.
    size_t first_status = response.find("200 OK");
    ASSERT_NE(first_status, std::string::npos);

    size_t second_status = response.find("200 OK", first_status + 1);
    EXPECT_NE(second_status, std::string::npos);

    // Verify that the POST body was processed.
    EXPECT_NE(response.find("Received: Hello"), std::string::npos);

    // Verify that the second GET request was processed.
    EXPECT_NE(response.find("Hello there!"), std::string::npos);

    close(client_fd);
}

// Test 54: Verifies that HTTP-like content inside a request body is not parsed as a separate request.
TEST_F(ServerIntegrationTests, PreservesHttpLikeContentInsideRequestBody) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // This text resembles a valid HTTP request, but it is part of the POST body.
    std::string body =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string first_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n"
        "\r\n" + body;

    // A genuine second request follows the POST body.
    std::string second_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    std::string combined_request = first_request + second_request;

    // Send both requests together.
    size_t total_sent = 0;

    while (total_sent < combined_request.size()) {
        ssize_t bytes_sent = send(
            client_fd,
            combined_request.c_str() + total_sent,
            combined_request.size() - total_sent,
            0
        );

        ASSERT_GT(bytes_sent, 0);
        total_sent += static_cast<size_t>(bytes_sent);
    }

    // Read both responses until the server closes the connection.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);
    }

    EXPECT_EQ(bytes_received, 0);

    // Exactly two responses should exist: one for POST and one for GET.
    size_t first_status = response.find("200 OK");
    ASSERT_NE(first_status, std::string::npos);

    size_t second_status = response.find("200 OK", first_status + 1);
    EXPECT_NE(second_status, std::string::npos);

    // The POST response should contain the complete HTTP-like body.
    EXPECT_NE(response.find("Received: " + body), std::string::npos);

    close(client_fd);
}

// Test 55: Verifies that a request body received in multiple chunks is reconstructed correctly.
TEST_F(ServerIntegrationTests, HandlesRequestBodyReceivedInMultipleChunks) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // Declare the complete body size before sending any body data.
    std::string headers =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 10\r\n"
        "Connection: close\r\n"
        "\r\n";

    ASSERT_EQ(
        send(client_fd, headers.c_str(), headers.size(), 0),
        static_cast<ssize_t>(headers.size())
    );

    // Send the body in separate chunks.
    std::string first_chunk = "Hello";
    std::string second_chunk = "World";

    ASSERT_EQ(
        send(client_fd, first_chunk.c_str(), first_chunk.size(), 0),
        static_cast<ssize_t>(first_chunk.size())
    );

    // Give the server an opportunity to receive the first chunk separately.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    ASSERT_EQ(
        send(client_fd, second_chunk.c_str(), second_chunk.size(), 0),
        static_cast<ssize_t>(second_chunk.size())
    );

    // Read the response until the server closes the connection.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);
    }

    EXPECT_EQ(bytes_received, 0);
    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Received: HelloWorld"), std::string::npos);

    close(client_fd);
}

// Test 56: Verifies that HTTP headers received in multiple chunks are reconstructed correctly.
TEST_F(ServerIntegrationTests, HandlesHeadersReceivedInMultipleChunks) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // Split the request headers before the header terminator.
    std::string first_chunk =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n";

    std::string second_chunk =
        "Content-Length: 5\r\n"
        "Connection: close\r\n"
        "\r\n";

    std::string body = "Hello";

    // Send the first part of the headers.
    ASSERT_EQ(
        send(client_fd, first_chunk.c_str(), first_chunk.size(), 0),
        static_cast<ssize_t>(first_chunk.size())
    );

    // Allow the server to receive the incomplete headers.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Send the remaining headers.
    ASSERT_EQ(
        send(client_fd, second_chunk.c_str(), second_chunk.size(), 0),
        static_cast<ssize_t>(second_chunk.size())
    );

    // Send the body separately.
    ASSERT_EQ(
        send(client_fd, body.c_str(), body.size(), 0),
        static_cast<ssize_t>(body.size())
    );

    // Receive the response.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);
    }

    EXPECT_EQ(bytes_received, 0);
    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Received: Hello"), std::string::npos);

    close(client_fd);
}

// Test 57: Verifies that a header terminator split across TCP chunks is detected correctly.
TEST_F(ServerIntegrationTests, HandlesHeaderTerminatorSplitAcrossChunks) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // Send all headers except the final two CRLF bytes.
    std::string first_chunk =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n";

    std::string second_chunk = "\r";
    std::string third_chunk = "\n";

    ASSERT_EQ(
        send(client_fd, first_chunk.c_str(), first_chunk.size(), 0),
        static_cast<ssize_t>(first_chunk.size())
    );

    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Send the first byte of the final CRLF.
    ASSERT_EQ(send(client_fd, second_chunk.c_str(), second_chunk.size(), 0), 1);

    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // Complete the header terminator.
    ASSERT_EQ(send(client_fd, third_chunk.c_str(), third_chunk.size(), 0), 1);

    // Receive the response until the server closes the connection.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);
    }

    EXPECT_EQ(bytes_received, 0);
    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);

    close(client_fd);
}

// Test 58: Verifies that a POST request with a zero-length body is handled correctly.
TEST_F(ServerIntegrationTests, HandlesPostRequestWithZeroLengthBody) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 0\r\n"
        "Connection: close\r\n"
        "\r\n";

    // Send the complete request.
    ASSERT_EQ(
        send(client_fd, request.c_str(), request.size(), 0),
        static_cast<ssize_t>(request.size())
    );

    // Receive the response.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);
    }

    EXPECT_EQ(bytes_received, 0);
    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Received: "), std::string::npos);

    close(client_fd);
}

// Test 59: Verifies that a request containing many valid headers is processed correctly.
TEST_F(ServerIntegrationTests, HandlesRequestWithLargeNumberOfHeaders) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // Construct a request containing 100 valid custom headers.
    std::string request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n";

    for (int i = 0; i < 100; ++i) {
        request += "X-Test-" + std::to_string(i) + ": valid-value\r\n";
    }

    request += "Connection: close\r\n\r\n";

    // Send the complete request.
    size_t total_sent = 0;

    while (total_sent < request.size()) {
        ssize_t bytes_sent = send(
            client_fd,
            request.c_str() + total_sent,
            request.size() - total_sent,
            0
        );

        ASSERT_GT(bytes_sent, 0);
        total_sent += static_cast<size_t>(bytes_sent);
    }

    // Receive the response.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);
    }

    EXPECT_EQ(bytes_received, 0);
    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);

    close(client_fd);
}

// Test 60: Verify shutdown waits for an active client to disconnect
TEST_F(ServerIntegrationTests, WaitsForActiveClientBeforeShutdown) {
    ASSERT_GT(server_pid, 0);

    // Connect a client to the server
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Send an incomplete request so the worker remains occupied
    std::string incomplete_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n";

    ASSERT_EQ(
        send(client_fd, incomplete_request.data(),
             incomplete_request.size(), 0),
        static_cast<ssize_t>(incomplete_request.size())
    );

    // Give the server time to accept and assign the connection
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // Request graceful shutdown
    ASSERT_EQ(kill(server_pid, SIGTERM), 0);

    // The server should still be running while the client is connected
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    int status = 0;
    EXPECT_EQ(waitpid(server_pid, &status, WNOHANG), 0);

    // Disconnect the client to allow the worker to finish
    close(client_fd);

    // Wait for the server to exit
    bool exited = false;

    for (int i = 0; i < 40; i++) {
        pid_t result = waitpid(server_pid, &status, WNOHANG);

        if (result == server_pid) {
            exited = true;
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    // Force cleanup if graceful shutdown fails
    if (!exited) {
        kill(server_pid, SIGKILL);
        waitpid(server_pid, nullptr, 0);
    }

    server_pid = -1;

    EXPECT_TRUE(exited)
        << "Server did not finish shutdown after client disconnect";

    ASSERT_TRUE(exited);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
}

// Test 61: Verify the server handles fragmented chunked request delivery
TEST_F(ServerIntegrationTests, HandlesFragmentedChunkedRequest) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);

    ASSERT_EQ(
        connect(client_fd, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)),
        0
    );

    // Split the request across multiple TCP writes.
    std::vector<std::string> fragments = {
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Connection: close\r\n"
        "\r\n",

        "5",

        "\r\nHe",

        "llo\r\n",

        "0\r\n",

        "\r\n"
    };

    for (const auto& fragment : fragments) {
        size_t total_sent = 0;

        while (total_sent < fragment.size()) {
            ssize_t sent = send(
                client_fd,
                fragment.data() + total_sent,
                fragment.size() - total_sent,
                0
            );

            ASSERT_GT(sent, 0);
            total_sent += static_cast<size_t>(sent);
        }

        // Allow the server to process this fragment before sending the next.
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    // Receive the complete response.
    std::string response;
    char buffer[1024];

    ssize_t received;

    while ((received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, received);
    }

    EXPECT_EQ(received, 0);
    EXPECT_NE(response.find("200 OK"), std::string::npos);
    EXPECT_NE(response.find("Received: Hello"), std::string::npos);

    close(client_fd);
}

// Test 62: Verify pipelined requests following a chunked POST body
TEST_F(ServerIntegrationTests, HandlesPipelinedRequestsAfterChunkedBody) {
    int client_fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_NE(client_fd, -1);

    sockaddr_in server_address{};
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons(8080);
    server_address.sin_addr.s_addr = inet_addr("127.0.0.1");

    ASSERT_EQ(
        connect(client_fd,
                reinterpret_cast<sockaddr*>(&server_address),
                sizeof(server_address)),
        0
    );

    // First request: POST with a chunked body.
    std::string first_request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n"
        "5\r\n"
        "Hello\r\n"
        "0\r\n"
        "\r\n";

    // Second request: GET, asking the server to close afterwards.
    std::string second_request =
        "GET /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";

    // Send both requests together.
    std::string combined_request = first_request + second_request;

    size_t total_sent = 0;

    while (total_sent < combined_request.size()) {
        ssize_t bytes_sent = send(
            client_fd,
            combined_request.data() + total_sent,
            combined_request.size() - total_sent,
            0
        );

        ASSERT_GT(bytes_sent, 0);
        total_sent += static_cast<size_t>(bytes_sent);
    }

    // Read both responses until the server closes the connection.
    std::string response;
    char buffer[1024];

    ssize_t bytes_received;

    while ((bytes_received = recv(client_fd, buffer, sizeof(buffer), 0)) > 0) {
        response.append(buffer, bytes_received);
    }

    EXPECT_EQ(bytes_received, 0);

    // Both requests should receive successful responses.
    size_t first_status = response.find("200 OK");
    ASSERT_NE(first_status, std::string::npos);

    size_t second_status = response.find("200 OK", first_status + 1);
    EXPECT_NE(second_status, std::string::npos);

    EXPECT_NE(response.find("Received: Hello"), std::string::npos);
    EXPECT_NE(response.find("Hello there!"), std::string::npos);

    close(client_fd);
}