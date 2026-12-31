#include "utils/Runtime.hpp"

#include <simdjson.h>
#include <iostream>
#include <thread>
#include <algorithm>
#include <pthread.h>
#include <sched.h>


std::uint64_t epochNs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count()
    );
}

bool pinThread(int cpu) {
    if (cpu < 0 || cpu >= CPU_SETSIZE)
        return false;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    return pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0;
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
        return {};
    auto first = msg.find_first_not_of(" \t\r\n");
    if (msg[first] != '{')
        return {};
    auto body = msg.substr(first + 1, end - first - 1);
    return std::string(msg.substr(0, end)) + (body.find_first_not_of(" \t\r\n") == std::string_view::npos ? "" : ",") +
        "\"_E\":" + std::to_string(ts) + "}" + std::string(msg.substr(end + 1));
}

std::string streamName(std::string_view msg) {
    thread_local simdjson::dom::parser parser;
    auto document = parser.parse(msg.data(), msg.size());
    std::string_view name;
    if (document["stream"].get_string().get(name))
        return {};
    return std::string(name);
}

std::string FailureState::message() const {
    const std::lock_guard lock(mutex);
    return error;
}

void FailureState::fail(std::string message) {
    const std::lock_guard lock(mutex);
    if (error.empty())
        error = std::move(message);
    hasError.store(true, std::memory_order_release);
}
