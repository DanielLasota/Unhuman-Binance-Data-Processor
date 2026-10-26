#pragma once

#include <cstdint>
#include <string_view>

enum class Market : std::uint8_t {
    Unknown = 0,
    Spot = 1,
    UsdMFutures = 2,
    CoinMFutures = 3
};

constexpr std::string_view toString(
    Market market
) {
    switch (market) {
        case Market::Spot:
            return "SPOT";
        case Market::UsdMFutures:
            return "USD_M_FUTURES";
        case Market::CoinMFutures:
            return "COIN_M_FUTURES";
        default:
            return "UNKNOWN";
    }
}
