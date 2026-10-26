#pragma once

#include <cstdint>
#include <stdexcept>
#include <string_view>

enum class SaveTargetEnum : std::uint8_t {
    Json,
    Zip,
    Backblaze,
    ListenOnlyForTestPurposes
};

constexpr std::string_view toString(
    SaveTargetEnum saveTarget
) {
    switch (saveTarget) {
        case SaveTargetEnum::Json:
            return "json";
        case SaveTargetEnum::Zip:
            return "zip";
        case SaveTargetEnum::Backblaze:
            return "backblaze";
        case SaveTargetEnum::ListenOnlyForTestPurposes:
            return "listen_only_for_test_purposes";
    }
    throw std::invalid_argument("Invalid SaveTargetEnum value");
}
