
#include <gtest/gtest.h>
#include "network/Socket.hpp"

#include <sys/socket.h>
#include <netinet/in.h>
#include <utility>
#include <fcntl.h>
#include <cerrno>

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

// Test 4: Verify that move construction transfers socket ownership
TEST(SocketTests, MoveConstructorTransfersOwnership) {
    Socket original = createListeningSocket("127.0.0.1", 0, 5);
    ASSERT_TRUE(original);

    int original_fd = original.get();

    Socket moved(std::move(original));

    EXPECT_FALSE(original);
    EXPECT_TRUE(moved);
    EXPECT_EQ(moved.get(), original_fd);
}

// Test 5: Verify that move assignment transfers socket ownership
TEST(SocketTests, MoveAssignmentTransfersOwnership) {
    Socket source = createListeningSocket("127.0.0.1", 0, 5);
    Socket destination = createListeningSocket("127.0.0.1", 0, 5);

    ASSERT_TRUE(source);
    ASSERT_TRUE(destination);

    int source_fd = source.get();
    int destination_fd = destination.get();

    destination = std::move(source);

    EXPECT_FALSE(source);
    EXPECT_TRUE(destination);
    EXPECT_EQ(destination.get(), source_fd);

    // The destination's previously owned descriptor must be closed.
    errno = 0;
    EXPECT_EQ(fcntl(destination_fd, F_GETFD), -1);
    EXPECT_EQ(errno, EBADF);
}
