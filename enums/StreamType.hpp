#pragma once

#include <cstdint>

enum class StreamType : std::uint8_t {
    Unknown = 0,
    DifferenceDepthStream = 1,
    TradeStream = 2,
    DepthSnapshot = 3,
    FinalDepthSnapshot = 4
};
