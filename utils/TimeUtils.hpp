#pragma once

#include <chrono>
#include <format>
#include <string>


inline std::string getUtcIsoTs() {
    return std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now()));
}
