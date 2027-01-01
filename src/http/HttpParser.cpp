
#include "http/HttpParser.hpp"

#include <iostream>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <charconv>

// Validate HTTP header names against the allowed token characters
bool isValidHeaderName (const std::string& name){
    if(name.empty()) return false;

    const std::string allowed_special_chars = "!#$%&'*+-.^_`|~";

    for (unsigned char c: name){
        bool is_alpha_numeric = (c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9');

        bool is_special = allowed_special_chars.find(static_cast<char>(c)) != std::string::npos;

        if(!is_alpha_numeric && !is_special) return false;
    }

    return true;
}

//Validate HTTP header values against invalid control characters
bool isValidHeaderValue (const std::string& value){
    for (unsigned char c : value) {
        if ((c < 32 && c != '\t') || c == 127) {
            return false;
        }
    }

    return true; // All characters are valid
}

// Extract and validate HTTP request framing information
bool extractContentLength(
    const std::string& request,
    size_t header_end,
    size_t& content_length,
    int& status_code,
    std::string& status_message
) {
    content_length = 0;
    status_code = 0;
    status_message.clear();

    bool found = false;

    size_t request_line_end = request.find("\r\n");

    // Ensure the request line exists and ends before the header section
    if (request_line_end == std::string::npos ||
        request_line_end >= header_end) {
        status_code = 400;
        status_message = "Bad Request";
        return false;
    }

    size_t line_start = request_line_end + 2;

    while (line_start < header_end) {
        size_t line_end = request.find("\r\n", line_start);

        if (line_end == std::string::npos || line_end > header_end) {
            line_end = header_end;
        }

        std::string line = request.substr(
            line_start,
            line_end - line_start
        );

        size_t colon = line.find(':');

        // Reject malformed headers and empty header names
        if (colon == std::string::npos || colon == 0) {
            status_code = 400;
            status_message = "Bad Request";
            return false;
        }

        // Reject whitespace before the colon in an HTTP header name
        if (line[colon - 1] == ' ' || line[colon - 1] == '\t') {
            status_code = 400;
            status_message = "Bad Request";
            return false;
        }

        std::string key = line.substr(0, colon);

        if(!isValidHeaderName(key)){
            status_code = 400;
            status_message = "Bad Request";
            return false;
        }

        // HTTP header names are case-insensitive
        std::transform(key.begin(), key.end(), key.begin(),
            [](unsigned char c) {
                return std::tolower(c);
            }
        );

        // Chunked transfer encoding is not implemented yet
        if (key == "transfer-encoding") {
            status_code = 501;
            status_message = "Not Implemented";
            return false;
        }

        // Extract Content-Length
        if (key == "content-length") {
            if (found) {
                status_code = 400;
                status_message = "Bad Request";
                return false;
            }

            std::string value = line.substr(colon + 1);

            size_t start = value.find_first_not_of(" \t");
            size_t end = value.find_last_not_of(" \t");

            if (start == std::string::npos) {
                status_code = 400;
                status_message = "Bad Request";
                return false;
            }

            value = value.substr(start, end - start + 1);

            size_t parsed_length = 0;

            auto parse_result = std::from_chars(
                value.data(),
                value.data() + value.size(),
                parsed_length
            );

            if (parse_result.ec != std::errc{} ||
                parse_result.ptr != value.data() + value.size()) {
                status_code = 400;
                status_message = "Bad Request";
                return false;
            }

            content_length = parsed_length;
            found = true;
        }

        line_start = line_end + 2;
    }

    return true;
}

HttpRequest parsedRequest(const std::string& rawRequest) {
    HttpRequest parsed_request;

    size_t line_end = rawRequest.find("\r\n");

    if (line_end == std::string::npos) {
        std::cerr << "Missing request line terminator\n";
        return parsed_request;
    }

    size_t headers_end = rawRequest.find("\r\n\r\n");

    // Validate the header section
    if (headers_end == std::string::npos) {
        std::cerr << "Incomplete HTTP headers\n";
        return parsed_request;
    }

    std::string request_line = rawRequest.substr(0, line_end);

    // HTTP request-line components must be separated by single spaces.
    size_t first_space = request_line.find(' ');
    size_t second_space = request_line.find(' ', first_space + 1);

    if (first_space == std::string::npos ||
        second_space == std::string::npos ||
        first_space == 0 ||
        second_space == first_space + 1 ||
        second_space == request_line.size() - 1 ||
        request_line.find(' ', second_space + 1) != std::string::npos) {

        std::cerr << "Invalid HTTP request line\n";
        return parsed_request;
    }

    parsed_request.method = request_line.substr(0, first_space);
    parsed_request.path = request_line.substr(
        first_space + 1,
        second_space - first_space - 1
    );
    parsed_request.version = request_line.substr(second_space + 1);

    // Validate the HTTP version
    if (parsed_request.version != "HTTP/1.1") {
        std::cerr << "Unsupported HTTP version\n";
        return parsed_request;
    }

    // Validate the HTTP method
    if (parsed_request.method != "GET" &&
        parsed_request.method != "POST") {
        std::cerr << "Unsupported HTTP method\n";
        parsed_request.unsupported_method = true;
        return parsed_request;
    }

    // Validate requested route
    if (parsed_request.path.empty() || parsed_request.path[0] != '/') {
        std::cerr << "Invalid request target\n";
        return parsed_request;
    }

    std::string headers = rawRequest.substr(
        line_end + 2,
        headers_end - (line_end + 2)
    );

    std::istringstream header_stream(headers);
    std::string header_line;

    while (std::getline(header_stream, header_line)) {
        // Remove the CR from the HTTP CRLF line terminator
        if (!header_line.empty() && header_line.back() == '\r') {
            header_line.pop_back();
        }
        
        //Reject obsolete folded headers
        if (!header_line.empty() && (header_line[0] == ' ' || header_line[0] == '\t')){
            std::cerr << "Obsolete folded header rejected\n";
            return parsed_request;
        }

        size_t colon_pos = header_line.find(':');

        if (colon_pos == std::string::npos) {
            std::cerr << "Malformed HTTP header\n";
            return parsed_request;
        }

        if (colon_pos == 0) {
            std::cerr << "Empty HTTP header name\n";
            return parsed_request;
        }

        std::string key = header_line.substr(0, colon_pos);

        if(!isValidHeaderName(key)){
            std::cerr << "Invalid HTTP header name\n";
            return parsed_request;
        }

        std::transform(key.begin(), key.end(), key.begin(),
            [](unsigned char c) {
                return std::tolower(c);
            }
        );

        std::string value = header_line.substr(colon_pos + 1);

        if(!isValidHeaderValue(value)){
            std::cerr << "Invalid HTTP header value\n";
            return parsed_request;
        }

        // Whitespace trimming
        size_t start = value.find_first_not_of(" \t\r");
        size_t end = value.find_last_not_of(" \t\r");

        value = (start == std::string::npos)
            ? ""
            : value.substr(start, end - start + 1);

        //Reject duplicate header names
        if(parsed_request.headers.find(key) != parsed_request.headers.end()){
            std::cerr << "Duplicate HTTP header\n";
            return parsed_request;
        }

        parsed_request.headers[key] = value;
    }

    //HTTP/1.1 requires exactly one non-empty Host header
    auto host = parsed_request.headers.find("host");

    if(host == parsed_request.headers.end() || host->second.empty()){
        std::cerr << "Missing or empty Host headers\n";
        return parsed_request;
    }

    parsed_request.valid = true;
    return parsed_request;
}

