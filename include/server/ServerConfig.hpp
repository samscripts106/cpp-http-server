#pragma once

#include <cstddef>
#include <string>
#include <chrono>

struct ServerConfig {
    // Network configuration
    std::string host = "127.0.0.1";
    int port = 8080;
    int backlog = 5;

    // Thread pool configuration
    std::size_t thread_count = 4;
    std::size_t max_queue_size = 100;

    // HTTP request limits
    std::size_t max_header_size = 16 * 1024;
    std::size_t max_body_size = 1024 * 1024;

    // Timeout configuration
    std::chrono::seconds request_timeout{10};
    std::chrono::seconds socket_timeout{5};
};