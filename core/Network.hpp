#pragma once

#include <curl/curl.h>
#include <atomic>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>
#include <vector>


bool initializeNetwork();
std::string websocketAccept(std::string_view key);
std::string base64(std::string_view data);
std::string urlEncode(std::string_view value);

struct HttpResponse {
        long status = 0;
        std::string body;
        std::string etag;
};

std::expected<HttpResponse, std::string> httpRequest(
    const std::string &source,
    const std::string &url,
    std::string_view method,
    std::string_view payload = {},
    const std::vector<std::string> &headers = {},
    const std::string &caFile = {},
    long timeoutSeconds = 120,
    const std::string &credentials = {},
    const std::string &signature = {},
    const std::atomic<bool> *stopFlag = nullptr,
    int *retryAfterSeconds = nullptr
);
