#include "network/Socket.hpp"

#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <utility>

// Take ownership of the supplied file descriptor.
Socket::Socket(int fd) noexcept : fd_(fd) {}

// Automatically release the owned socket.
Socket::~Socket() {
    if (fd_ != -1) {
        close(fd_);
    }
}

// Transfer ownership from another socket.
Socket::Socket(Socket&& other) noexcept : fd_(other.fd_) {
    other.fd_ = -1;
}

// Release the current socket and take ownership of another.
Socket& Socket::operator=(Socket&& other) noexcept {
    if (this != &other) {
        if (fd_ != -1) {
            close(fd_);
        }

        fd_ = other.fd_;
        other.fd_ = -1;
    }

    return *this;
}

// Return the underlying file descriptor without transferring ownership.
int Socket::get() const noexcept {
    return fd_;
}

// Check whether this object owns a valid descriptor.
Socket::operator bool() const noexcept {
    return fd_ != -1;
}

// Creates and prepares the listening socket using RAII.
Socket createListeningSocket(const std::string& ip, int port, int backlog) {

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);

    if (server_fd == -1) {
        perror("socket");
        return Socket();
    }

    // Immediately transfer ownership to the RAII object.
    Socket server_socket(server_fd);

    int opt = 1;

    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) == -1) {
        perror("setsockopt");
        return Socket();
    }

    // Configure the server's IP address and port.
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);

    if (inet_pton(AF_INET, ip.c_str(), &address.sin_addr) != 1) {
        std::cerr << "Invalid server IP address\n";
        return Socket();
    }

    if (bind(server_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == -1) {
        perror("bind");
        return Socket();
    }

    if (listen(server_fd, backlog) == -1) {
        perror("listen");
        return Socket();
    }

    // Transfer ownership to the returned Socket object.
    return server_socket;
}