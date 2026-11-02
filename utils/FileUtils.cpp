#include "utils/FileUtils.hpp"

#include <chrono>
#include <cctype>
#include <format>
#include <stdexcept>
#include <string_view>

std::string getBaseOfBlobFileName(const AssetParams &assetParameters) {
    if (assetParameters.pairs.size() != 1 || assetParameters.pairs.front().empty()) {
        throw std::invalid_argument("Expected exactly one non-empty pair");
    }

    std::string_view market;
    switch (assetParameters.market) {
        case Market::Unknown:
            market = "unknown";
            break;
        case Market::Spot:
            market = "spot";
            break;
        case Market::UsdMFutures:
            market = "usd_m_futures";
            break;
        case Market::CoinMFutures:
            market = "coin_m_futures";
            break;
        default:
            throw std::invalid_argument("Invalid market");
    }

    std::string_view streamType;
    switch (assetParameters.streamType) {
        case StreamType::Unknown:
            streamType = "unknown";
            break;
        case StreamType::DifferenceDepthStream:
            streamType = "difference_depth_stream";
            break;
        case StreamType::TradeStream:
            streamType = "trade_stream";
            break;
        case StreamType::DepthSnapshot:
            streamType = "depth_snapshot";
            break;
        case StreamType::FinalDepthSnapshot:
            streamType = "final_depth_snapshot";
            break;
        default:
            throw std::invalid_argument("Invalid stream type");
    }

    auto pair = assetParameters.pairs.front();
    for (char &character : pair) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }

    const auto formattedNowTimestamp = std::format(
        "{:%d-%m-%YT%H-%M-%SZ}",
        std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())
    );

    return std::format("binance_{}_{}_{}_{}", streamType, market, pair, formattedNowTimestamp);
}
