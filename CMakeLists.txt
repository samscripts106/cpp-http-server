cmake_minimum_required(VERSION 3.20)

project(cpp_http_server LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Main HTTP server executable
add_executable(http_server
    src/main.cpp
    src/http/HttpParser.cpp
    src/http/HttpResponse.cpp
    src/server/Server.cpp
    src/router/Router.cpp
    src/network/Socket.cpp
    src/concurrency/ThreadPool.cpp
)

target_include_directories(http_server PRIVATE include)

# Download and configure GoogleTest
include(FetchContent)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
)

FetchContent_MakeAvailable(googletest)

# Enable CTest
enable_testing()

include(GoogleTest)

# Build the project and run all registered tests
add_custom_target(check
    COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure
    DEPENDS http_server parser_tests response_tests router_tests socket_tests server_integration_tests thread_pool_tests
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
)

# cmake --build build --target check

# HTTP parser unit tests
add_executable(parser_tests
    tests/HttpParserTests.cpp
    src/http/HttpParser.cpp
)

target_include_directories(parser_tests PRIVATE include)

target_link_libraries(parser_tests PRIVATE GTest::gtest_main)

gtest_discover_tests(parser_tests)

# HTTP response unit tests
add_executable(response_tests
    tests/HttpResponseTests.cpp
    src/http/HttpResponse.cpp
)

target_include_directories(response_tests PRIVATE include)

target_link_libraries(response_tests PRIVATE GTest::gtest_main)

gtest_discover_tests(response_tests)


# HTTP router unit tests
add_executable(router_tests
    tests/RouterTests.cpp
    src/router/Router.cpp
)

target_include_directories(router_tests PRIVATE include)

target_link_libraries(router_tests PRIVATE GTest::gtest_main)

gtest_discover_tests(router_tests)

# Network socket unit tests
add_executable(socket_tests
    tests/SocketTests.cpp
    src/network/Socket.cpp
)

target_include_directories(socket_tests PRIVATE include)

target_link_libraries(socket_tests PRIVATE GTest::gtest_main)

gtest_discover_tests(socket_tests)

# HTTP server integration tests
add_executable(server_integration_tests
    tests/ServerIntegrationTests.cpp
)

target_link_libraries(server_integration_tests PRIVATE GTest::gtest_main)

gtest_discover_tests(server_integration_tests)

# Thread Pool unit tests
add_executable(thread_pool_tests
    tests/ThreadPoolTests.cpp
    src/concurrency/ThreadPool.cpp
)

target_link_libraries(thread_pool_tests
    GTest::gtest_main
)

target_include_directories(thread_pool_tests PRIVATE include)

gtest_discover_tests(thread_pool_tests)