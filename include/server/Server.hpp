#pragma once
#include <string>
#include "router/Router.hpp"
#include "concurrency/ThreadPool.hpp"
#include "server/ServerConfig.hpp"
#include <cstddef>

struct RequestReadResult{
    std::string request; //Complete raw HTTP req
    std::string body; // Decoded HTTP request body
    std::size_t content_length = 0; //Exact validated body length
    int status_code = 0; //0 means successfull reception
    std::string status_message; //HTTP reason phrase for an error 
    bool transport_error = false; //True if receiving failed due to a socket/networks error
};

class Server{
public:
    void start(); //manages the server life cycle
    void registerRoute(const std::string& method, const std::string& path, Router::Handler handler);
    explicit Server(const ServerConfig& config = ServerConfig{});
    // A Server owns its thread pool and must have a single owner.
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    Server(Server&&) = delete;
    Server& operator=(Server&&) = delete;

private:
    void handleClient(int client_fd);
    RequestReadResult readRequest(int client_fd, std::string& pending_data);
    Router router;
    ServerConfig config;
    bool sendAll (int client_fd, const std::string& data);
    ThreadPool thread_pool;
};