
#include <gtest/gtest.h>
#include "http/HttpParser.hpp"

#include <string>

// Test 1: Valid HTTP GET request
TEST(HttpParserTests, ParsesValidGetRequest) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_TRUE(request.valid);
    EXPECT_EQ(request.method, "GET");
    EXPECT_EQ(request.path, "/");
    EXPECT_EQ(request.version, "HTTP/1.1");
}

// Test 2: Valid HTTP POST request
TEST(HttpParserTests, ParsesValidPostRequest) {
    std::string rawRequest =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 5\r\n"
        "\r\n"
        "Hello";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_TRUE(request.valid);
    EXPECT_EQ(request.method, "POST");
    EXPECT_EQ(request.path, "/hello");
}

// Test 3: Reject invalid request line
TEST(HttpParserTests, RejectsInvalidRequestLine) {
    std::string rawRequest =
        "GET\r\n"
        "Host: localhost\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

// Test 4: Reject unsupported HTTP version
TEST(HttpParserTests, RejectsUnsupportedHttpVersion) {
    std::string rawRequest =
        "GET / HTTP/1.0\r\n"
        "Host: localhost\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

// Test 5: Reject unsupported HTTP method
TEST(HttpParserTests, RejectsUnsupportedMethod) {
    std::string rawRequest =
        "DELETE / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
    EXPECT_TRUE(request.unsupported_method);
}

// Test 6: Accept valid Content-Length
TEST(HttpParserTests, AcceptsValidContentLength) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 5\r\n"
        "\r\n"
        "Hello";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    bool result = extractContentLength(
        request, request.find("\r\n\r\n"),
        content_length, status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(content_length, 5);
    EXPECT_EQ(status_code, 0);
}

// Test 7: Reject duplicate Content-Length
TEST(HttpParserTests, RejectsDuplicateContentLength) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 5\r\n"
        "Content-Length: 5\r\n"
        "\r\n";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    bool result = extractContentLength(
        request, request.find("\r\n\r\n"),
        content_length, status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
}

// Test 8: Reject non-numeric Content-Length
TEST(HttpParserTests, RejectsInvalidContentLength) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: abc\r\n"
        "\r\n";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    bool result = extractContentLength(
        request, request.find("\r\n\r\n"),
        content_length, status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
}

// Test 9: Accept a valid Content-Length larger than the default 1 MB limit
TEST(HttpParserTests, AcceptsLargeContentLength) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 1048577\r\n"
        "\r\n";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    bool result = extractContentLength(
        request, request.find("\r\n\r\n"),
        content_length, status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(content_length, 1048577);
    EXPECT_EQ(status_code, 0);
}

// Test 10: Reject Transfer-Encoding
TEST(HttpParserTests, RejectsTransferEncoding) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    bool result = extractContentLength(
        request, request.find("\r\n\r\n"),
        content_length, status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 501);
}

// Test 11: Reject malformed header without colon
TEST(HttpParserTests, RejectsMalformedHeader) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "Host localhost\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

// Test 12: Reject empty header name
TEST(HttpParserTests, RejectsEmptyHeaderName) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        ": localhost\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

// Test 13: Reject whitespace before header colon
TEST(HttpParserTests, RejectsWhitespaceBeforeHeaderColon) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host : localhost\r\n"
        "\r\n";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    bool result = extractContentLength(
        request, request.find("\r\n\r\n"),
        content_length, status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
}

// Test 14: Accept zero Content-Length
TEST(HttpParserTests, AcceptsZeroContentLength) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 0\r\n"
        "\r\n";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    bool result = extractContentLength(
        request, request.find("\r\n\r\n"),
        content_length, status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(content_length, 0);
}

// Test 15: Reject empty Content-Length
TEST(HttpParserTests, RejectsEmptyContentLength) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length:\r\n"
        "\r\n";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    bool result = extractContentLength(
        request, request.find("\r\n\r\n"),
        content_length, status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
}

//Test 16: Reject invalid header names for parsedrequest()
TEST(HttpParserTests, RejectsInvalidHeaderName) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "Bad@Header: value\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

//Test 17: Reject invalid header names for extractContentLength()
TEST(HttpParserTests, RejectsInvalidHeaderNameInContentLengthExtraction) {
    std::string rawRequest =
        "POST / HTTP/1.1\r\n"
        "Bad@Header: value\r\n"
        "\r\n";

    size_t content_length = 0;
    int status_code = 0;
    std::string status_message;

    size_t header_end = rawRequest.find("\r\n\r\n");

    bool result = extractContentLength(
        rawRequest,
        header_end,
        content_length,
        status_code,
        status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
    EXPECT_EQ(status_message, "Bad Request");
}

//Test 18: Reject missing host
TEST(HttpParserTests, RejectsMissingHostHeader) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

//Test 19: Reject empty host
TEST(HttpParserTests, RejectsEmptyHostHeader) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "Host:   \r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

//Test 20: Reject duplicate Host
TEST(HttpParserTests, RejectsDuplicateHostHeaders) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "host: example.com\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

//Test 21: Accept valid Host
TEST(HttpParserTests, AcceptsValidHostHeader) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "Host: localhost:8080\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_TRUE(request.valid);
    EXPECT_EQ(request.headers["host"], "localhost:8080");
}

//Test 22: Reject obsolete folded headers 
TEST(HttpParserTests, RejectsObsoleteFoldedHeader) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "X-Test: value\r\n"
        " continuation-value\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

//Test 23: Reject duplicate HTTP headers
TEST(HttpParserTests, RejectsDuplicateGeneralHeaders) {
    std::string rawRequest =
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Type: text/plain\r\n"
        "content-type: application/json\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

// Test 24: Reject tabs in request line
TEST(HttpParserTests, RejectsTabsInRequestLine) {
    std::string rawRequest =
        "GET\t/\tHTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}

// Test 25: Reject multiple spaces in request line
TEST(HttpParserTests, RejectsMultipleSpacesInRequestLine) {
    std::string rawRequest =
        "GET  /  HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "\r\n";

    HttpRequest request = parsedRequest(rawRequest);

    EXPECT_FALSE(request.valid);
}
