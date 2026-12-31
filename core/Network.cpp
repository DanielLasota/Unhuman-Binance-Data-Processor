#include "core/Network.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <memory>
#include <openssl/evp.h>


bool initializeNetwork() {
    static const bool ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    return ready;
}

std::string base64(std::string_view data) {
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    for (std::size_t i = 0; i < data.size(); i += 3) {
        auto a = static_cast<unsigned char>(data[i]);
        auto b = i + 1 < data.size() ? static_cast<unsigned char>(data[i + 1]) : 0;
        auto c = i + 2 < data.size() ? static_cast<unsigned char>(data[i + 2]) : 0;
        result += alphabet[a >> 2];
        result += alphabet[((a & 3) << 4) | (b >> 4)];
        result += i + 1 < data.size() ? alphabet[((b & 15) << 2) | (c >> 6)] : '=';
        result += i + 2 < data.size() ? alphabet[c & 63] : '=';
    }
    return result;
}

std::string websocketAccept(std::string_view key) {
    std::string input(key);
    input += "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::array<unsigned char, 20> digest{};
    unsigned int length = 0;
    if (EVP_Digest(input.data(), input.size(), digest.data(), &length, EVP_sha1(), nullptr) != 1 ||
        length != digest.size())
        return {};
    return base64({reinterpret_cast<const char *>(digest.data()), digest.size()});
}

std::string urlEncode(std::string_view value) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    for (unsigned char ch : value) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~')
            result += static_cast<char>(ch);
        else {
            result += '%';
            result += hex[ch >> 4];
            result += hex[ch & 15];
        }
    }
    return result;
}

std::expected<HttpResponse, std::string> httpRequest(
    const std::string &source,
    const std::string &url,
    std::string_view method,
    std::string_view payload,
    const std::vector<std::string> &headers,
    const std::string &caFile,
    long timeoutSeconds,
    const std::string &credentials,
    const std::string &signature,
    const std::atomic<bool> *stopFlag,
    int *retryAfterSeconds
) {
    if (retryAfterSeconds)
        *retryAfterSeconds = 0;
    if (!initializeNetwork() || source.empty())
        return std::unexpected("HTTPS requires a configured kernel interface");
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle)
        return std::unexpected("Cannot initialize HTTPS client");
    CURLcode result = CURLE_OK;
    const auto set = [&](CURLoption option, auto value) {
        if (result == CURLE_OK)
            result = curl_easy_setopt(handle.get(), option, value);
    };
    const auto local = "host!" + source;
    set(CURLOPT_URL, url.c_str());
    set(CURLOPT_INTERFACE, local.c_str());
    set(CURLOPT_IPRESOLVE, static_cast<long>(CURL_IPRESOLVE_V4));
    set(CURLOPT_PROXY, "");
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_CONNECTTIMEOUT, std::min(timeoutSeconds, 15L));
    set(CURLOPT_TIMEOUT, timeoutSeconds);
    set(CURLOPT_SSL_VERIFYPEER, 1L);
    set(CURLOPT_SSL_VERIFYHOST, 2L);
    set(CURLOPT_TCP_NODELAY, 1L);
    set(CURLOPT_HTTP_VERSION, static_cast<long>(CURL_HTTP_VERSION_1_1));
    set(CURLOPT_PROTOCOLS_STR, "https");
    if (!caFile.empty())
        set(CURLOPT_CAINFO, caFile.c_str());
    const std::string methodString(method);
    set(CURLOPT_CUSTOMREQUEST, methodString.c_str());
    if (method != "GET") {
        set(CURLOPT_POSTFIELDS, payload.empty() ? "" : payload.data());
        set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.size()));
    }
    if (!credentials.empty()) {
        set(CURLOPT_USERPWD, credentials.c_str());
        set(CURLOPT_AWS_SIGV4, signature.c_str());
    }
    curl_slist *list{};
    for (const auto &header : headers) {
        auto *next = curl_slist_append(list, header.c_str());
        if (!next) {
            curl_slist_free_all(list);
            return std::unexpected("Cannot allocate HTTPS headers");
        }
        list = next;
    }
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> owner(list, curl_slist_free_all);
    set(CURLOPT_HTTPHEADER, list);
    HttpResponse response;
    constexpr std::size_t maxBody = 32 * 1024 * 1024;
    response.body.reserve(maxBody);
    set(
        CURLOPT_WRITEFUNCTION,
        +[](char *data, std::size_t size, std::size_t count, void *context) -> std::size_t {
            auto &body = static_cast<HttpResponse *>(context)->body;
            if (size != 1 || count > maxBody - body.size())
                return CURL_WRITEFUNC_ERROR;
            body.append(data, count);
            return count;
        }
    );
    set(CURLOPT_WRITEDATA, &response);
    if (stopFlag) {
        set(CURLOPT_NOPROGRESS, 0L);
        set(
            CURLOPT_XFERINFOFUNCTION,
            +[](void *context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
                return static_cast<const std::atomic<bool> *>(context)->load() ? 1 : 0;
            }
        );
        set(CURLOPT_XFERINFODATA, stopFlag);
    }
    if (result == CURLE_OK)
        result = curl_easy_perform(handle.get());
    if (result != CURLE_OK)
        return std::unexpected(std::string("HTTPS transport failed (") + curl_easy_strerror(result) + ")");
    char *ip{};
    if (curl_easy_getinfo(handle.get(), CURLINFO_LOCAL_IP, &ip) != CURLE_OK || !ip || source != ip)
        return std::unexpected("Unexpected kernel source address");
    if (curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &response.status) != CURLE_OK)
        return std::unexpected("Missing HTTP status");
    if (retryAfterSeconds && (response.status == 429 || response.status == 418)) {
        curl_off_t wait{};
        if (curl_easy_getinfo(handle.get(), CURLINFO_RETRY_AFTER, &wait) != CURLE_OK || wait <= 0)
            wait = response.status == 429 ? 60 : 259200;
        *retryAfterSeconds = static_cast<int>(std::min<curl_off_t>(wait, std::numeric_limits<int>::max()));
    }
    if (response.status < 200 || response.status >= 300)
        return std::unexpected("HTTP status " + std::to_string(response.status));
    curl_header *header{};
    if (curl_easy_header(handle.get(), "ETag", 0, CURLH_HEADER, -1, &header) == CURLHE_OK)
        response.etag = header->value;
    return response;
}
