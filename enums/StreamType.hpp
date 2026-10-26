#pragma once

#include <cstdint>
#include <string_view>

enum class StreamType : std::uint8_t {
    Unknown = 0,
    DifferenceDepthStream = 1,
    TradeStream = 2,
    DepthSnapshot = 3,
    FinalDepthSnapshot = 4
};

constexpr std::string_view toString(
    StreamType streamType
) {
    switch (streamType) {
        case StreamType::DifferenceDepthStream:
            return "DIFFERENCE_DEPTH_STREAM";
        case StreamType::TradeStream:
            return "TRADE_STREAM";
        case StreamType::DepthSnapshot:
            return "DEPTH_SNAPSHOT";
        case StreamType::FinalDepthSnapshot:
            return "FINAL_DEPTH_SNAPSHOT";
        default:
            return "UNKNOWN";
    }
}
