#include "core/URLFactory.hpp"

#include <cctype>
#include <iostream>
#include <stdexcept>
#include <string_view>


std::string URLFactory::getDifferenceDepthSnapshotUrl(const AssetParams &ap, const std::optional<int> limit) {
    if (ap.pairs.empty() || ap.pairs.front().empty()) {
        throw std::invalid_argument("A depth snapshot requires a non-empty pair");
    }

    std::string_view baseUrl;
    int maxLimit;
    switch (ap.market) {
        case Market::Spot:
            baseUrl = "https://api.binance.com/api/v3/depth?symbol=";
            maxLimit = 5000;
            break;
        case Market::UsdMFutures:
            baseUrl = "https://fapi.binance.com/fapi/v1/depth?symbol=";
            maxLimit = 1000;
            break;
        case Market::CoinMFutures:
            baseUrl = "https://dapi.binance.com/dapi/v1/depth?symbol=";
            maxLimit = 1000;
            break;
        default:
            throw std::invalid_argument("Unsupported market for a depth snapshot");
    }

    const int actualLimit = limit.value_or(maxLimit);
    if (actualLimit <= 0) {
        throw std::invalid_argument("Depth snapshot limit must be positive");
    }
    if (actualLimit > maxLimit) {
        std::cout << "Limit " << actualLimit << " exceeds maximum allowed limit " << maxLimit << " for " << baseUrl
                  << ". This may cause a 400 response\n";
    }

    auto pair = ap.pairs.front();
    for (char &character : pair)
        character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
    return std::string(baseUrl) + pair + "&limit=" + std::to_string(actualLimit);
}

std::string URLFactory::getStreamUrl(const AssetParams &ap) {
    if (ap.pairs.empty()) {
        throw std::invalid_argument("A stream requires at least one pair");
    }

    std::string_view baseUrl;
    switch (ap.market) {
        case Market::Spot:
            baseUrl = "wss://stream.binance.com:443/stream?streams=";
            break;
        case Market::UsdMFutures:
            baseUrl = "wss://fstream.binance.com/stream?streams=";
            break;
        case Market::CoinMFutures:
            baseUrl = "wss://dstream.binance.com/stream?streams=";
            break;
        default:
            throw std::invalid_argument("Unsupported market for a stream");
    }

    std::string_view streamSuffix;
    switch (ap.streamType) {
        case StreamType::TradeStream:
            streamSuffix = "@trade";
            break;
        case StreamType::DifferenceDepthStream:
            streamSuffix = "@depth@100ms";
            break;
        default:
            throw std::invalid_argument("Unsupported WebSocket stream type");
    }

    std::string streams;
    for (const auto &pair : ap.pairs) {
        if (pair.empty()) {
            throw std::invalid_argument("A stream pair cannot be empty");
        }
        if (!streams.empty()) {
            streams += '/';
        }
        for (const unsigned char character : pair) {
            streams += static_cast<char>(std::tolower(character));
        }
        streams += streamSuffix;
    }

    std::string url = std::string(baseUrl) + streams;
    if (ap.market == Market::Spot) {
        url += "&timeUnit=microsecond";
    }
    return url;
}
