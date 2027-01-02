
#pragma once

#include "HttpRequest.hpp"
#include <string>
#include <cstddef>

HttpRequest parsedRequest(const std::string& rawRequest);

enum class BodyFraming {
    ContentLength,
    Chunked
};

struct RequestFraming {
    BodyFraming type = BodyFraming::ContentLength;
    size_t content_length = 0;
};

// Extract and validate HTTP request framing information.
bool extractRequestFraming(
    const std::string& request,
    size_t header_end,
    RequestFraming& framing,
    int& status_code,
    std::string& status_message
);

// Decode an HTTP chunked transfer-encoded body.
bool decodeChunkedBody(
    const std::string& encoded_body,
    std::string& decoded_body,
    size_t max_body_size,
    size_t& consumed_size,
    bool& incomplete,
    int& status_code,
    std::string& status_message
);

// Extract and validate HTTP request framing information
bool extractContentLength(
    const std::string& request,
    size_t header_end,
    size_t& content_length,
    int& status_code,
    std::string& status_message
);
