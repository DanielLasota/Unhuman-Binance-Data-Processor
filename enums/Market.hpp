#pragma once

#include <cstdint>

enum class Market : std::uint8_t {
    Unknown = 0,
    Spot = 1,
    UsdMFutures = 2,
    CoinMFutures = 3
};
