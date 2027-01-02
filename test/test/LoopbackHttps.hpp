#pragma once

#include "test/test/IngressFixture.hpp"
#include <charconv>


namespace {
std::string httpsDestination;

void useLoopbackHttps(std::string_view port) {
    std::uint16_t number{};
    const auto end = port.data() + port.size();
    const auto [ptr, error] = std::from_chars(port.data(), end, number);
    check(error == std::errc{} && ptr == end && number && initializeNetwork(), "loopback HTTPS configuration");
    httpsDestination = "::127.0.0.1:" + std::to_string(number);
}
}

extern "C" CURLcode __real_curl_easy_perform(CURL *handle);

extern "C" CURLcode __wrap_curl_easy_perform(CURL *handle) {
    check(!httpsDestination.empty(), "unconfigured test HTTPS");
    auto *rule = curl_slist_append(nullptr, httpsDestination.c_str());
    check(rule && curl_easy_setopt(handle, CURLOPT_CONNECT_TO, rule) == CURLE_OK, "HTTPS redirect");
    const auto result = __real_curl_easy_perform(handle);
    check(curl_easy_setopt(handle, CURLOPT_CONNECT_TO, nullptr) == CURLE_OK, "redirect release");
    curl_slist_free_all(rule);
    return result;
}
