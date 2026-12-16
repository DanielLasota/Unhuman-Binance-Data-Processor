#include "core/Network.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <system_error>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif


void initializeNetwork() {
    static std::once_flag flag;
    std::call_once(flag, [] {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
            throw std::runtime_error("Cannot initialize curl");
    });
}

void secureRandom(void *data, std::size_t size) {
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, static_cast<PUCHAR>(data), static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) <
        0)
        throw std::runtime_error("Random generation failed");
#else
    if (RAND_bytes(static_cast<unsigned char *>(data), static_cast<int>(size)) != 1)
        throw std::runtime_error("Random generation failed");
#endif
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
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA1_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("Cannot initialize SHA1");
    auto result = BCryptHash(
        algorithm,
        nullptr,
        0,
        reinterpret_cast<PUCHAR>(input.data()),
        static_cast<ULONG>(input.size()),
        digest.data(),
        static_cast<ULONG>(digest.size())
    );
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (result < 0)
        throw std::runtime_error("SHA1 failed");
#else
    unsigned int length = 0;
    if (EVP_Digest(input.data(), input.size(), digest.data(), &length, EVP_sha1(), nullptr) != 1)
        throw std::runtime_error("SHA1 failed");
#endif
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

void configureHttp(CURL *handle, const std::string &url, const std::string &caFile, long timeoutSeconds) {
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, std::min(timeoutSeconds, 15L));
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(handle, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(handle, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    if (!caFile.empty())
        curl_easy_setopt(handle, CURLOPT_CAINFO, caFile.c_str());
}

std::string quotedNetworkDetail(std::string_view value) {
    std::string text = "\"";
    for (unsigned char ch : value) {
        if (ch == '\n')
            text += "\\n";
        else if (ch == '\r')
            text += "\\r";
        else if (ch < 32 || ch >= 127)
            text += std::format("\\x{:02x}", ch);
        else {
            if (ch == '"' || ch == '\\')
                text += '\\';
            text += static_cast<char>(ch);
        }
    }
    text += '"';
    return text;
}

std::string curlFailure(CURL *handle, std::string_view operation, CURLcode result) {
    long socketError = 0;
    if (result != CURLE_OK)
        curl_easy_getinfo(handle, CURLINFO_OS_ERRNO, &socketError);
    auto details = std::format(
        "operation={} curlCode={} curlError={}",
        operation,
        static_cast<int>(result),
        quotedNetworkDetail(curl_easy_strerror(result))
    );
    if (socketError)
        details += std::format(
            " socketError={} systemError={}",
            socketError,
            quotedNetworkDetail(std::system_category().message(static_cast<int>(socketError)))
        );
    return details;
}

HttpResponse httpRequest(
    const std::string &url,
    std::string_view method,
    std::string_view payload,
    const std::vector<std::string> &headers,
    const std::string &caFile,
    long timeoutSeconds,
    const std::string &credentials,
    const std::string &signature,
    const std::atomic<bool> *stopFlag
) {
    initializeNetwork();
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle)
        throw std::bad_alloc();
    configureHttp(handle.get(), url, caFile, timeoutSeconds);
    std::string methodString(method);
    curl_easy_setopt(handle.get(), CURLOPT_CUSTOMREQUEST, methodString.c_str());
    if (method != "GET") {
        curl_easy_setopt(handle.get(), CURLOPT_POSTFIELDS, payload.empty() ? "" : payload.data());
        curl_easy_setopt(handle.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.size()));
    }
    if (!credentials.empty()) {
        curl_easy_setopt(handle.get(), CURLOPT_USERPWD, credentials.c_str());
        curl_easy_setopt(handle.get(), CURLOPT_AWS_SIGV4, signature.c_str());
    }
    curl_slist *list = nullptr;
    for (const auto &header : headers) {
        auto *next = curl_slist_append(list, header.c_str());
        if (!next) {
            curl_slist_free_all(list);
            throw std::bad_alloc();
        }
        list = next;
    }
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> owner(list, curl_slist_free_all);
    curl_easy_setopt(handle.get(), CURLOPT_HTTPHEADER, list);
    HttpResponse response;
    curl_easy_setopt(
        handle.get(),
        CURLOPT_WRITEFUNCTION,
        +[](char *data, std::size_t size, std::size_t count, void *context) -> std::size_t {
            auto &body = static_cast<HttpResponse *>(context)->body;
            auto bytes = size * count;
            if (bytes > 32 * 1024 * 1024 || body.size() + bytes > 32 * 1024 * 1024)
                return 0;
            try {
                body.append(data, bytes);
            } catch (...) {
                return 0;
            }
            return bytes;
        }
    );
    curl_easy_setopt(handle.get(), CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(
        handle.get(),
        CURLOPT_HEADERFUNCTION,
        +[](char *data, std::size_t size, std::size_t count, void *context) -> std::size_t {
            auto bytes = size * count;
            try {
                std::string_view line(data, bytes);
                if (line.size() >= 5) {
                    std::string key(line.substr(0, 5));
                    std::ranges::transform(key, key.begin(), [](unsigned char ch) {
                        return static_cast<char>(std::tolower(ch));
                    });
                    if (key == "etag:") {
                        auto value = line.substr(5);
                        auto start = value.find_first_not_of(" \t");
                        auto end = value.find_last_not_of(" \t\r\n");
                        if (start != std::string_view::npos && end >= start)
                            static_cast<HttpResponse *>(context)->etag =
                                std::string(value.substr(start, end - start + 1));
                    }
                }
            } catch (...) {
                return 0;
            }
            return bytes;
        }
    );
    curl_easy_setopt(handle.get(), CURLOPT_HEADERDATA, &response);
    if (stopFlag) {
        curl_easy_setopt(handle.get(), CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(
            handle.get(),
            CURLOPT_XFERINFOFUNCTION,
            +[](void *context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
                return static_cast<const std::atomic<bool> *>(context)->load() ? 1 : 0;
            }
        );
        curl_easy_setopt(handle.get(), CURLOPT_XFERINFODATA, stopFlag);
    }
    auto result = curl_easy_perform(handle.get());
    curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &response.status);
    if (result != CURLE_OK || response.status < 200 || response.status >= 300)
        throw std::runtime_error(
            std::format(
                "HTTP request failed httpStatus={} {}",
                response.status,
                curlFailure(handle.get(), "curl_easy_perform", result)
            )
        );
    return response;
}
