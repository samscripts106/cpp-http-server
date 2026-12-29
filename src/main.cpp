#include <iostream>
#include <string>
#include <cstring>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <sstream>
#include <unordered_map>
#include <algorithm>
#include <cctype>
#include <csignal>
#include <pthread.h>
#include "http/HttpRequest.hpp"
#include "http/HttpParser.hpp"
#include "http/HttpResponse.hpp"
#include "server/Server.hpp"

int main(){
    // block shutdown signals so worker thread inherit the blocked signal mask
    sigset_t shutdown_signals;
    sigemptyset(&shutdown_signals);
    sigaddset(&shutdown_signals, SIGINT);
    sigaddset(&shutdown_signals, SIGTERM);

    if (pthread_sigmask(SIG_BLOCK, &shutdown_signals, nullptr) != 0){
        std::cerr << "Failed to block shutdown signals\n";
        return 1;
    }

    // Prevent a disconnected client from terminating the server during send().
    std::signal(SIGPIPE, SIG_IGN);

    Server server;

    server.registerRoute("GET", "/", [](const HttpRequest& request) {
        HttpResponse response;
        response.body = "Welcome to my C++ server!";
        return response;
    });

    server.registerRoute("GET", "/hello", [](const HttpRequest& request) {
        HttpResponse response;
        response.body = "Hello there!";
        return response;
    });

    server.registerRoute("POST", "/hello", [](const HttpRequest& request) {
        HttpResponse response;
        response.body = "Received: " + request.body;
        return response;
    });

    server.start();

    return 0;
}