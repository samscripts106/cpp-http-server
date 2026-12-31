#pragma once

#include <string>

class Socket {
public:
    explicit Socket(int fd = -1) noexcept;
    ~Socket();

    // A socket must have exactly one owner.
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    // Allow ownership to be transferred.
    Socket(Socket&& other) noexcept;
    Socket& operator=(Socket&& other) noexcept;

    // Access the underlying file descriptor.
    int get() const noexcept;

    // Check whether the socket is valid.
    explicit operator bool() const noexcept;

private:
    int fd_;
};

// Creates and prepares the listening socket.
Socket createListeningSocket(const std::string& ip, int port, int backlog);