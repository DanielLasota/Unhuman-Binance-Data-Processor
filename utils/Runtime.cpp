#include "utils/Runtime.hpp"

#include <simdjson.h>
#include <iostream>
#include <thread>
#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif

std::uint64_t epochNs() {
#ifdef _WIN32
    FILETIME filetime;
    GetSystemTimePreciseAsFileTime(&filetime);
    return ((static_cast<std::uint64_t>(filetime.dwHighDateTime) << 32 | filetime.dwLowDateTime) -
            116444736000000000ULL) *
        100;
#else
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count()
    );
#endif
}

void pinThread(int cpu) {
#ifdef _WIN32
    if (cpu < 0 || cpu >= 64 || !SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR{1} << cpu)) {
        throw std::invalid_argument("Cannot apply configured CPU affinity");
    }
#else
    if (cpu < 0 || cpu >= CPU_SETSIZE)
        throw std::invalid_argument("Invalid configured CPU");
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    if (pthread_setaffinity_np(pthread_self(), sizeof(set), &set))
        throw std::invalid_argument("Cannot apply configured CPU affinity");
#endif
}

bool sleepWithFlagCheck(const std::atomic<bool> &stopFlag, std::chrono::milliseconds duration) {
    auto deadline = std::chrono::steady_clock::now() + duration;
    while (!stopFlag.load(std::memory_order_acquire)) {
        auto remaining = deadline - std::chrono::steady_clock::now();
        if (remaining <= std::chrono::steady_clock::duration::zero())
            return true;
        std::this_thread::sleep_for(
            std::min(remaining, std::chrono::steady_clock::duration(std::chrono::milliseconds(20)))
        );
    }
    return false;
}

std::string jsonQuote(std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    std::string result = "\"";
    for (unsigned char ch : value) {
        if (ch == '"' || ch == '\\') {
            result += '\\';
            result += static_cast<char>(ch);
        } else if (ch < 32) {
            result += "\\u00";
            result += hex[ch >> 4];
            result += hex[ch & 15];
        } else
            result += static_cast<char>(ch);
    }
    return result + '"';
}

std::string withReceiveTimestamp(std::string_view msg, std::uint64_t ts) {
    auto end = msg.find_last_not_of(" \t\r\n");
    if (end == std::string_view::npos || msg[end] != '}')
        throw std::invalid_argument("Expected a JSON object");
    auto first = msg.find_first_not_of(" \t\r\n");
    if (msg[first] != '{')
        throw std::invalid_argument("Expected a JSON object");
    auto body = msg.substr(first + 1, end - first - 1);
    return std::string(msg.substr(0, end)) + (body.find_first_not_of(" \t\r\n") == std::string_view::npos ? "" : ",") +
        "\"_E\":" + std::to_string(ts) + "}" + std::string(msg.substr(end + 1));
}

std::string streamName(std::string_view msg) {
    thread_local simdjson::dom::parser parser;
    auto document = parser.parse(msg.data(), msg.size());
    return std::string(std::string_view(document["stream"].get_string()));
}

void FailureState::capture() {
    const std::lock_guard lock(mutex);
    if (!error)
        error = std::current_exception();
    hasError.store(true, std::memory_order_release);
}

void FailureState::rethrow() const {
    const std::lock_guard lock(mutex);
    if (error)
        std::rethrow_exception(error);
}

void FailureState::fail(std::string message) {
    const std::lock_guard lock(mutex);
    if (!error)
        error = std::make_exception_ptr(std::runtime_error(std::move(message)));
    hasError.store(true, std::memory_order_release);
}
