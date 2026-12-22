
#pragma once

#include "HttpRequest.hpp"
#include <string>
#include <cstddef>

HttpRequest parsedRequest(const std::string& rawRequest);

// Extract and validate HTTP request framing information
bool extractContentLength(
    const std::string& request,
    size_t header_end,
    size_t& content_length,
    int& status_code,
    std::string& status_message
);
