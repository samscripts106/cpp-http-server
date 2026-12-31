
#include <gtest/gtest.h>
#include "network/Socket.hpp"

#include <sys/socket.h>
#include <netinet/in.h>

// Test 1: Verify that a listening socket is created successfully
TEST(SocketTests, CreatesListeningSocket) {
    Socket server_socket = createListeningSocket("127.0.0.1", 0, 5);

    EXPECT_TRUE(server_socket);
}

// Test 2: Verify that an invalid IP address is rejected
TEST(SocketTests, RejectsInvalidIPAddress) {
    Socket server_socket = createListeningSocket("invalid-ip", 8080, 5);

    EXPECT_FALSE(server_socket);
}

// Test 3: Verify that binding to an already occupied port fails
TEST(SocketTests, RejectsAlreadyOccupiedPort) {
    // Create the first socket using port 0 (OS selects an available port)
    Socket first_socket = createListeningSocket("127.0.0.1", 0, 5);

    ASSERT_TRUE(first_socket);

    sockaddr_in address{};
    socklen_t address_length = sizeof(address);

    ASSERT_EQ(
        getsockname(
            first_socket.get(),
            reinterpret_cast<sockaddr*>(&address),
            &address_length
        ),
        0
    );

    int occupied_port = ntohs(address.sin_port);

    // Attempt to create another listening socket on the same port
    Socket second_socket = createListeningSocket("127.0.0.1", occupied_port, 5);

    EXPECT_FALSE(second_socket);
}
