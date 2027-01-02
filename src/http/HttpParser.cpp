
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

// Validate HTTP chunk extensions.
// Grammar: ;name[=value] with optional whitespace around separators.
bool isValidChunkExtensions(const std::string& extensions) {
    size_t position = 0;

    while (position < extensions.size()) {

        // Every extension must begin with a semicolon.
        if (extensions[position] != ';') {
            return false;
        }

        position++;

        // Skip optional whitespace.
        while (position < extensions.size() &&
               (extensions[position] == ' ' ||
                extensions[position] == '\t')) {
            position++;
        }

        // Extract extension name.
        size_t name_start = position;

        while (position < extensions.size() &&
               extensions[position] != '=' &&
               extensions[position] != ';' &&
               extensions[position] != ' ' &&
               extensions[position] != '\t') {
            position++;
        }

        std::string name = extensions.substr(
            name_start, position - name_start
        );

        if (!isValidHeaderName(name)) {
            return false;
        }

        // Skip optional whitespace before '=' or next extension.
        while (position < extensions.size() &&
               (extensions[position] == ' ' ||
                extensions[position] == '\t')) {
            position++;
        }

        // Extension value is optional.
        if (position < extensions.size() &&
            extensions[position] == '=') {

            position++;

            while (position < extensions.size() &&
                   (extensions[position] == ' ' ||
                    extensions[position] == '\t')) {
                position++;
            }

            if (position >= extensions.size()) {
                return false;
            }

            if (extensions[position] == '"') {

                // Parse a quoted-string value.
                position++;
                bool closed = false;

                while (position < extensions.size()) {
                    unsigned char c = extensions[position++];

                    if (c == '"') {
                        closed = true;
                        break;
                    }

                    if (c == '\\') {
                        if (position >= extensions.size()) {
                            return false;
                        }

                        unsigned char escaped = extensions[position++];

                        if (escaped < 32 || escaped == 127) {
                            return false;
                        }
                    }
                    else if ((c < 32 && c != '\t') ||
                             c == 127 || c == '"') {
                        return false;
                    }
                }

                if (!closed) {
                    return false;
                }
            }
            else {
                // Parse an unquoted token value.
                size_t value_start = position;

                while (position < extensions.size() &&
                       extensions[position] != ';' &&
                       extensions[position] != ' ' &&
                       extensions[position] != '\t') {
                    position++;
                }

                std::string value = extensions.substr(
                    value_start, position - value_start
                );

                if (!isValidHeaderName(value)) {
                    return false;
                }
            }
        }

        // Skip optional whitespace before another extension.
        while (position < extensions.size() &&
               (extensions[position] == ' ' ||
                extensions[position] == '\t')) {
            position++;
        }

        if (position < extensions.size() &&
            extensions[position] != ';') {
            return false;
        }
    }

    return true;
}

bool extractRequestFraming(
    const std::string& request,
    size_t header_end,
    RequestFraming& framing,
    int& status_code,
    std::string& status_message
) {
    framing = RequestFraming{};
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

        if (key == "transfer-encoding") {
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

            std::transform(value.begin(), value.end(), value.begin(),
                [](unsigned char c) {
                    return std::tolower(c);
                }
            );

            if (value != "chunked") {
                status_code = 501;
                status_message = "Not Implemented";
                return false;
            }

            framing.type = BodyFraming::Chunked;
            found = true;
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

            framing.type = BodyFraming::ContentLength;
            framing.content_length = parsed_length;
            found = true;
        }
        line_start = line_end + 2;
    }
    return true;
}

bool extractContentLength(
    const std::string& request,
    size_t header_end,
    size_t& content_length,
    int& status_code,
    std::string& status_message
) {
    RequestFraming framing;

    if (!extractRequestFraming(
            request,
            header_end,
            framing,
            status_code,
            status_message
        )) {
        return false;
    }

    if (framing.type == BodyFraming::Chunked) {
        status_code = 501;
        status_message = "Not Implemented";
        return false;
    }

    content_length = framing.content_length;
    return true;
}


bool decodeChunkedBody(
    const std::string& encoded_body,
    std::string& decoded_body,
    size_t max_body_size,
    size_t& consumed_size,
    bool& incomplete,
    int& status_code,
    std::string& status_message
) {
    decoded_body.clear();
    status_code = 0;
    status_message.clear();
    incomplete = false;
    consumed_size = 0;
    size_t position = 0;

    while (true) {

        // Find the end of the chunk-size line
        size_t line_end = encoded_body.find("\r\n", position);

        if (line_end == std::string::npos) {
            incomplete = true;
            return false;
        }

        // Extract the hexadecimal chunk size
        std::string size_line = encoded_body.substr(
            position,
            line_end - position
        );

        // Validate chunk extensions before parsing the chunk size.
        size_t extension_pos = size_line.find(';');

        if (extension_pos != std::string::npos) {
            std::string extensions = size_line.substr(extension_pos);

            if (!isValidChunkExtensions(extensions)) {
                status_code = 400;
                status_message = "Bad Request";
                return false;
            }

            size_line = size_line.substr(0, extension_pos);
        }

        if (size_line.empty()) {
            status_code = 400;
            status_message = "Bad Request";
            return false;
        }

        size_t chunk_size = 0;

        auto parse_result = std::from_chars(
            size_line.data(),
            size_line.data() + size_line.size(),
            chunk_size,
            16
        );

        if (parse_result.ec != std::errc{} ||
            parse_result.ptr != size_line.data() + size_line.size()) {
            status_code = 400;
            status_message = "Bad Request";
            return false;
        }

        position = line_end + 2;

        // A zero-sized chunk marks the end of the body
        if (chunk_size == 0) {

            if (encoded_body.size() - position < 2) {
                // A bare LF cannot begin a valid trailer or CRLF terminator.
                if (position < encoded_body.size() &&
                    encoded_body[position] == '\n') {

                    status_code = 400;
                    status_message = "Bad Request";
                    return false;
                }

                // Other bytes may be the beginning of an incomplete trailer.
                incomplete = true;
                return false;
            }

            if (encoded_body.compare(position, 2, "\r\n") == 0) {
                consumed_size = position + 2;
                return true;
            }

            // Validate each trailer field until the final empty line
            while (true) {
                size_t trailer_line_end = encoded_body.find("\r\n", position);

                if (trailer_line_end == std::string::npos) {
                    incomplete = true;
                    return false;
                }

                // An empty line terminates the trailer section
                if (trailer_line_end == position) {
                    position += 2;
                    consumed_size = position;
                    return true;
                }

                std::string trailer = encoded_body.substr(
                    position,
                    trailer_line_end - position
                );

                size_t colon = trailer.find(':');

                if (colon == std::string::npos || colon == 0 ||
                    trailer[colon - 1] == ' ' ||
                    trailer[colon - 1] == '\t') {
                    status_code = 400;
                    status_message = "Bad Request";
                    return false;
                }

                std::string name = trailer.substr(0, colon);
                std::string value = trailer.substr(colon + 1);

                if (!isValidHeaderName(name) ||
                    !isValidHeaderValue(value)) {
                    status_code = 400;
                    status_message = "Bad Request";
                    return false;
                }

                // These fields must not appear in trailers
                std::transform(
                    name.begin(),
                    name.end(),
                    name.begin(),
                    [](unsigned char c) {
                        return static_cast<char>(std::tolower(c));
                    }
                );

                if (name == "content-length" ||
                    name == "transfer-encoding" ||
                    name == "host") {
                    status_code = 400;
                    status_message = "Bad Request";
                    return false;
                }

                position = trailer_line_end + 2;
            }
        }

        // Prevent decoded body from exceeding configured limit
        if (decoded_body.size() > max_body_size ||
            chunk_size > max_body_size - decoded_body.size()) {
            status_code = 413;
            status_message = "Content Too Large";
            return false;
        }

        // Ensure the complete chunk data exists.
        if (position > encoded_body.size() ||
            chunk_size > encoded_body.size() - position) {
            incomplete = true;
            return false;
        }

        // Check whether the complete CRLF terminator exists.
        size_t remaining = encoded_body.size() - position - chunk_size;

        if (remaining < 2) {

            // Only CR can begin a valid CRLF terminator.
            if (remaining == 1 &&
                encoded_body[position + chunk_size] != '\r') {

                status_code = 400;
                status_message = "Bad Request";
                return false;
            }

            incomplete = true;
            return false;
        }

        decoded_body.append(
            encoded_body,
            position,
            chunk_size
        );

        position += chunk_size;

        if (encoded_body.size() - position < 2) {
            // Only CR can begin a valid chunk-data terminator.
            if (position < encoded_body.size() &&
                encoded_body[position] != '\r') {

                status_code = 400;
                status_message = "Bad Request";
                return false;
            }

            incomplete = true;
            return false;
        }

        // Every chunk's data must be followed by CRLF
        if (encoded_body.compare(position, 2, "\r\n") != 0) {
            status_code = 400;
            status_message = "Bad Request";
            return false;
        }

        position += 2;
    }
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

