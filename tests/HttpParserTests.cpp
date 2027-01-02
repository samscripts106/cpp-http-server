#include <gtest/gtest.h>
#include "http/HttpParser.hpp"

#include <string>
#include <vector>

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

// Test 26: Accept valid chunked Transfer-Encoding
TEST(HttpParserTests, AcceptsChunkedTransferEncoding) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n";

    RequestFraming framing;
    int status_code = 0;
    std::string status_message;

    bool result = extractRequestFraming(
        request,
        request.find("\r\n\r\n"),
        framing,
        status_code,
        status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(framing.type, BodyFraming::Chunked);
    EXPECT_EQ(status_code, 0);
}

// Test 27: Reject duplicate Transfer-Encoding headers
TEST(HttpParserTests, RejectsDuplicateTransferEncoding) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n";

    RequestFraming framing;
    int status_code = 0;
    std::string status_message;

    bool result = extractRequestFraming(
        request,
        request.find("\r\n\r\n"),
        framing,
        status_code,
        status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
}

// Test 28: Reject Content-Length combined with Transfer-Encoding
TEST(HttpParserTests, RejectsConflictingRequestFraming) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Content-Length: 5\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n";

    RequestFraming framing;
    int status_code = 0;
    std::string status_message;

    bool result = extractRequestFraming(
        request,
        request.find("\r\n\r\n"),
        framing,
        status_code,
        status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
}

// Test 29: Reject unsupported transfer coding
TEST(HttpParserTests, RejectsUnsupportedTransferEncoding) {
    std::string request =
        "POST /hello HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Transfer-Encoding: gzip\r\n"
        "\r\n";

    RequestFraming framing;
    int status_code = 0;
    std::string status_message;

    bool result = extractRequestFraming(
        request,
        request.find("\r\n\r\n"),
        framing,
        status_code,
        status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 501);
}

// Test 30: Decode a single chunk
TEST(HttpParserTests, DecodesSingleChunk) {
    std::string encoded = "5\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello");
    EXPECT_EQ(consumed_size, encoded.size());
    EXPECT_EQ(status_code, 0);
}

// Test 31: Decode multiple chunks
TEST(HttpParserTests, DecodesMultipleChunks) {
    std::string encoded =
        "5\r\nHello\r\n"
        "6\r\n World\r\n"
        "0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello World");
    EXPECT_EQ(consumed_size, encoded.size());
}

// Test 32: Decode empty chunked body
TEST(HttpParserTests, DecodesEmptyChunkedBody) {
    std::string encoded = "0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_TRUE(decoded.empty());
    EXPECT_EQ(consumed_size, encoded.size());
}

// Test 33: Reject invalid chunk size
TEST(HttpParserTests, RejectsInvalidChunkSize) {
    std::string encoded = "XYZ\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
}

// Test 34: Reject missing CRLF after chunk data
TEST(HttpParserTests, RejectsMissingChunkDataCRLF) {
    std::string encoded = "5\r\nHelloXX0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 400);
}

// Test 35: Reject decoded body exceeding maximum size
TEST(HttpParserTests, RejectsChunkedBodyExceedingLimit) {
    std::string encoded = "5\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 4, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 413);
}


// Test 36: Incomplete chunk-size line should request more data
TEST(HttpParserTests, DetectsIncompleteChunkSizeLine) {
    std::string encoded = "5\r";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_TRUE(incomplete);
    EXPECT_EQ(status_code, 0);
}

// Test 37: Incomplete chunk data should request more data
TEST(HttpParserTests, DetectsIncompleteChunkData) {
    std::string encoded = "5\r\nHel";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_TRUE(incomplete);
    EXPECT_EQ(status_code, 0);
}

// Test 38: Incomplete terminating chunk should request more data
TEST(HttpParserTests, DetectsIncompleteTerminatingChunk) {
    std::string encoded = "5\r\nHello\r\n0\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_TRUE(incomplete);
    EXPECT_EQ(status_code, 0);
}


// Test 39: Accept a chunk with a valid extension
TEST(HttpParserTests, DecodesChunkWithExtension) {
    std::string encoded = "5;name=value\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello");
    EXPECT_EQ(consumed_size, encoded.size());
}

// Test 40: Accept multiple chunk extensions
TEST(HttpParserTests, DecodesChunkWithMultipleExtensions) {
    std::string encoded = "5;name=value;type=text\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello");
    EXPECT_EQ(consumed_size, encoded.size());
}

// Test 41: Reject an invalid hexadecimal chunk size with an extension
TEST(HttpParserTests, RejectsInvalidChunkSizeWithExtension) {
    std::string encoded = "XYZ;name=value\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}


// Test 42: Accept a valid trailer field
TEST(HttpParserTests, DecodesChunkedBodyWithTrailer) {
    std::string encoded =
        "5\r\nHello\r\n"
        "0\r\n"
        "X-Checksum: abc123\r\n"
        "\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello");
    EXPECT_EQ(consumed_size, encoded.size());
}

// Test 43: Accept multiple trailer fields
TEST(HttpParserTests, DecodesChunkedBodyWithMultipleTrailers) {
    std::string encoded =
        "5\r\nHello\r\n"
        "0\r\n"
        "X-Checksum: abc123\r\n"
        "X-Source: test\r\n"
        "\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello");
    EXPECT_EQ(consumed_size, encoded.size());
}

// Test 44: Reject Content-Length in trailers
TEST(HttpParserTests, RejectsContentLengthTrailer) {
    std::string encoded =
        "0\r\n"
        "Content-Length: 5\r\n"
        "\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 45: Reject Transfer-Encoding in trailers
TEST(HttpParserTests, RejectsTransferEncodingTrailer) {
    std::string encoded =
        "0\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 46: Reject Host in trailers
TEST(HttpParserTests, RejectsHostTrailer) {
    std::string encoded =
        "0\r\n"
        "Host: localhost\r\n"
        "\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 47: Reject malformed trailer fields
TEST(HttpParserTests, RejectsMalformedTrailerField) {
    std::string encoded =
        "0\r\n"
        "InvalidTrailerWithoutColon\r\n"
        "\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}


// Test 48: A partial CRLF after the zero chunk is incomplete
TEST(HttpParserTests, DetectsIncompleteZeroChunkTerminator) {
    std::string encoded = "0\r\n\r";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_TRUE(incomplete);
    EXPECT_EQ(status_code, 0);
}

// Test 49: A bare LF cannot begin the zero-chunk terminator or a trailer
TEST(HttpParserTests, RejectsBareLFAfterZeroChunk) {
    std::string encoded = "0\r\n\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}


// Test 50: A partial CRLF after chunk data is incomplete
TEST(HttpParserTests, DetectsIncompleteChunkDataTerminator) {
    std::string encoded = "5\r\nHello\r";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_TRUE(incomplete);
    EXPECT_EQ(status_code, 0);
}

// Test 51: A bare LF after chunk data is malformed
TEST(HttpParserTests, RejectsBareLFAfterChunkData) {
    std::string encoded = "5\r\nHello\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 52: An invalid byte after chunk data is malformed
TEST(HttpParserTests, RejectsInvalidChunkDataTerminator) {
    std::string encoded = "5\r\nHelloX";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 53: Accept a quoted chunk extension value
TEST(HttpParserTests, DecodesChunkWithQuotedExtension) {
    std::string encoded = "5;name=\"hello world\"\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello");
}

// Test 54: Reject an empty chunk extension name
TEST(HttpParserTests, RejectsEmptyChunkExtensionName) {
    std::string encoded = "5;=value\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 55: Reject a chunk extension with a missing value
TEST(HttpParserTests, RejectsMissingChunkExtensionValue) {
    std::string encoded = "5;name=\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 56: Reject an unterminated quoted extension value
TEST(HttpParserTests, RejectsUnterminatedQuotedChunkExtension) {
    std::string encoded = "5;name=\"hello\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 57: Reject an invalid unquoted extension value
TEST(HttpParserTests, RejectsInvalidUnquotedChunkExtensionValue) {
    std::string encoded = "5;name=hello@world\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 1024, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_FALSE(incomplete);
    EXPECT_EQ(status_code, 400);
}

// Test 58: Reject malformed chunk-size lines
TEST(HttpParserTests, RejectsMalformedChunkSizeLines) {
    const std::vector<std::string> invalid_lines = {
        "",       // Empty chunk size
        " 5",     // Leading whitespace
        "5 ",     // Trailing whitespace
        "+5",     // Leading plus sign
        "0x5",    // Hexadecimal prefix not permitted
        "5:bad",  // Invalid delimiter
        "5,abc"   // Invalid delimiter
    };

    for (const auto& line : invalid_lines) {
        std::string encoded = line + "\r\n";

        std::string decoded;
        size_t consumed_size = 0;
        bool incomplete = false;
        int status_code = 0;
        std::string status_message;

        bool result = decodeChunkedBody(
            encoded, decoded, 1024, consumed_size, incomplete,
            status_code, status_message
        );

        EXPECT_FALSE(result) << "Input: " << line;
        EXPECT_FALSE(incomplete) << "Input: " << line;
        EXPECT_EQ(status_code, 400) << "Input: " << line;
    }
}

// Test 59: Accept chunked body exactly at maximum size
TEST(HttpParserTests, AcceptsChunkedBodyAtExactLimit) {
    std::string encoded = "5\r\nHello\r\n0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 5, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello");
    EXPECT_EQ(status_code, 0);
}

// Test 60: Accept multiple chunks whose combined size equals the limit
TEST(HttpParserTests, AcceptsMultipleChunksAtExactLimit) {
    std::string encoded =
        "2\r\nHe\r\n"
        "3\r\nllo\r\n"
        "0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 5, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_TRUE(result);
    EXPECT_EQ(decoded, "Hello");
    EXPECT_EQ(status_code, 0);
}

// Test 61: Reject multiple chunks exceeding the combined size limit
TEST(HttpParserTests, RejectsMultipleChunksExceedingLimit) {
    std::string encoded =
        "2\r\nHe\r\n"
        "4\r\nllow\r\n"
        "0\r\n\r\n";

    std::string decoded;
    size_t consumed_size = 0;
    bool incomplete = false;
    int status_code = 0;
    std::string status_message;

    bool result = decodeChunkedBody(
        encoded, decoded, 5, consumed_size, incomplete,
        status_code, status_message
    );

    EXPECT_FALSE(result);
    EXPECT_EQ(status_code, 413);
}
