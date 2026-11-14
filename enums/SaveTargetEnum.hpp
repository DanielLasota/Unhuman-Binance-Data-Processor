#pragma once

#include <cstdint>
#include <stdexcept>
#include <string_view>

enum class SaveTargetEnum : std::uint8_t {
    Json,
    Zip,
    Backblaze
};

constexpr std::string_view toString(const SaveTargetEnum saveTarget) {
    switch (saveTarget) {
        case SaveTargetEnum::Json:
            return "json";
        case SaveTargetEnum::Zip:
            return "zip";
        case SaveTargetEnum::Backblaze:
            return "backblaze";
    }
    throw std::invalid_argument("Invalid SaveTargetEnum value");
}
