#pragma once

#include <atomic>
#include <chrono>
#include <format>
#include <string_view>
#ifdef __linux__
#include <sys/socket.h>
#include <unistd.h>
#endif


namespace FlightRecorder {
#ifdef __linux__
inline int channel = -1;
inline std::atomic<unsigned long long> lost{0};
#endif

inline bool active() noexcept {
#ifdef __linux__
    return channel >= 0;
#else
    return false;
#endif
}

inline bool emit(std::string_view event, std::string_view stream, std::string_view detail = {}) noexcept {
#ifdef __linux__
    if (!active())
        return false;
    try {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        const auto line = std::format(
            "{}\t{}\t{}\t{}\t{}\t{}",
            std::chrono::duration_cast<std::chrono::nanoseconds>(now).count(),
            lost.load(std::memory_order_relaxed),
            gettid(),
            event,
            stream,
            detail
        );
        if (line.size() <= 8192 &&
            send(channel, line.data(), line.size(), MSG_DONTWAIT | MSG_NOSIGNAL) == static_cast<ssize_t>(line.size()))
            return true;
    } catch (...) {
    }
    lost.fetch_add(1, std::memory_order_relaxed);
#else
    static_cast<void>(event);
    static_cast<void>(stream);
    static_cast<void>(detail);
#endif
    return false;
}
}
