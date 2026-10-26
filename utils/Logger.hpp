#pragma once

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <locale>
#include <mutex>
#include <sstream>
#include <string_view>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

enum class LogLevel {
    Info,
    Warning,
    Error
};

// TODO: Rewrite logging so it never blocks Client data reception: move formatting and output off ingress threads, use nonblocking event handoff with an explicit overflow policy, and measure receive-path overhead.
inline void logMessage(
    std::string_view message,
    LogLevel level = LogLevel::Info,
    std::string_view source = "MainProcess"
) {
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    const auto now = std::chrono::system_clock::now();
    const auto seconds = std::chrono::floor<std::chrono::seconds>(now);
    const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(now - seconds).count();
    const auto time = std::chrono::system_clock::to_time_t(seconds);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &time);
    const auto process = _getpid();
#else
    gmtime_r(&time, &utc);
    const auto process = getpid();
#endif
    const auto levelName = level == LogLevel::Error ? "ERROR" : level == LogLevel::Warning ? "WARNING" : "INFO";
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::put_time(&utc, "%Y-%m-%dT%H:%M:%S") << '.' << std::setfill('0') << std::setw(3) << milliseconds << "Z [" << std::setfill(' ') << std::left << std::setw(14) << source << " @" << std::right << std::setw(5) << process << "] " << std::left << std::setw(5) << levelName << " -- " << message << '\n';
    auto &stream = level == LogLevel::Info ? std::cout : std::cerr;
    stream << output.str() << std::flush;
}
