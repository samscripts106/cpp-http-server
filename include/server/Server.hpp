#pragma once
#include <string>
#include "router/Router.hpp"
#include "concurrency/ThreadPool.hpp"

struct RequestReadResult{
    std::string request; //Complete raw HTTP req
    size_t content_length = 0; //Exact validated body length
    int status_code = 0; //0 means successfull reception
    std::string status_message; //HTTP reason phrase for an error 
    bool transport_error = false; //True if receiving failed due to a socket/networks error
};

class Server{
public:
    void start(); //manages the server life cycle
    void registerRoute(const std::string& method, const std::string& path, Router::Handler handler);
    Server(size_t thread_count = 4);

private:
    int createSocket();
    void handleClient(int client_fd);
    RequestReadResult readRequest(int client_fd, std::string& pending_data);
    Router router;
    bool sendAll (int client_fd, const std::string& data);
    ThreadPool thread_pool;
};