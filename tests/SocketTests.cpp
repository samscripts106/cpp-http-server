#include <gtest/gtest.h>
#include "network/Socket.hpp"

#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

// Test 1: Verify that a listening socket is created successfully
TEST(SocketTests, CreatesListeningSocket) {
    int server_fd = createListeningSocket("127.0.0.1", 0, 5);

    EXPECT_NE(server_fd, -1);

    if (server_fd != -1) {
        close(server_fd);
    }
}

// Test 2: Verify that an invalid IP address is rejected
TEST(SocketTests, RejectsInvalidIPAddress) {
    int server_fd = createListeningSocket("invalid-ip", 8080, 5);

    EXPECT_EQ(server_fd, -1);
}

// Test 3: Verify that binding to an already occupied port fails
TEST(SocketTests, RejectsAlreadyOccupiedPort) {
    // Create the first socket using port 0 (OS selects an available port)
    int first_fd = createListeningSocket("127.0.0.1", 0, 5);

    ASSERT_NE(first_fd, -1);

    sockaddr_in address{};
    socklen_t address_length = sizeof(address);

    ASSERT_EQ(
        getsockname(first_fd, reinterpret_cast<sockaddr*>(&address), &address_length),
        0
    );

    int occupied_port = ntohs(address.sin_port);

    // Attempt to create another listening socket on the same port
    int second_fd = createListeningSocket("127.0.0.1", occupied_port, 5);

    EXPECT_EQ(second_fd, -1);

    close(first_fd);

    if (second_fd != -1) {
        close(second_fd);
    }
}
