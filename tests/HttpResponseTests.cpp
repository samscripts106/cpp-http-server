#include <gtest/gtest.h>
#include "http/HttpResponse.hpp"

// Test 1: Verify the default response status line
TEST(HttpResponseTests, GeneratesDefaultStatusLine) {
    HttpResponse response;

    std::string result = response.toString();

    EXPECT_TRUE(result.find("HTTP/1.1 200 OK\r\n") == 0);
}

// Test 2: Verify Content-Type header
TEST(HttpResponseTests, IncludesContentType) {
    HttpResponse response;
    response.content_type = "application/json";

    std::string result = response.toString();

    EXPECT_NE(result.find("Content-Type: application/json\r\n"), std::string::npos);
}

// Test 3: Verify Content-Length matches the body size
TEST(HttpResponseTests, CalculatesContentLength) {
    HttpResponse response;
    response.body = "Hello, world!";

    std::string result = response.toString();

    EXPECT_NE(result.find("Content-Length: 13\r\n"), std::string::npos);
}

// Test 4: Verify the body appears after the header terminator
TEST(HttpResponseTests, PlacesBodyAfterHeaders) {
    HttpResponse response;
    response.body = "Hello, world!";

    std::string result = response.toString();

    EXPECT_NE(result.find("\r\n\r\nHello, world!"), std::string::npos);
}
