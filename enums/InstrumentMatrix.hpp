#pragma once

#include <string>
#include <vector>
#include <algorithm>
#include <stdexcept>
#include "enums/Market.hpp"
#include "enums/StreamType.hpp"


struct InstrumentMatrix {
        struct MarketInstruments {
                std::vector<std::string> pairs{};
                std::vector<StreamType> streamTypes{StreamType::DifferenceDepthStream, StreamType::TradeStream};
        };

        MarketInstruments spot{};
        MarketInstruments usdMFutures{};
        MarketInstruments coinMFutures{};

        std::vector<StreamType> &getStreamTypes(Market market) {
            switch (market) {
                case Market::Spot:
                    return spot.streamTypes;
                case Market::UsdMFutures:
                    return usdMFutures.streamTypes;
                case Market::CoinMFutures:
                    return coinMFutures.streamTypes;
                default:
                    throw std::invalid_argument("Unknown market");
            }
        }

        [[nodiscard]] const std::vector<StreamType> &getStreamTypes(Market market) const {
            return const_cast<InstrumentMatrix *>(this)->getStreamTypes(market);
        }

        std::vector<std::string> &getPairs(Market market) {
            switch (market) {
                case Market::Spot:
                    return spot.pairs;
                case Market::UsdMFutures:
                    return usdMFutures.pairs;
                case Market::CoinMFutures:
                    return coinMFutures.pairs;
                default:
                    throw std::invalid_argument("Unknown market");
            }
        }

        [[nodiscard]] const std::vector<std::string> &getPairs(Market market) const {
            return const_cast<InstrumentMatrix *>(this)->getPairs(market);
        }

        [[nodiscard]] std::vector<Market> getMarkets() const {
            std::vector<Market> markets;
            for (auto market : {Market::Spot, Market::UsdMFutures, Market::CoinMFutures}) {
                if (!getPairs(market).empty() && !getStreamTypes(market).empty())
                    markets.push_back(market);
            }
            return markets;
        }

        void addPair(Market market, const std::string &pair) {
            auto &pairs = getPairs(market);
            if (std::ranges::find(pairs, pair) != pairs.end())
                throw std::invalid_argument("Instrument already exists");
            pairs.push_back(pair);
        }

        void removePair(Market market, const std::string &instrument) {
            auto &pairs = getPairs(market);
            auto it = std::ranges::find(pairs, instrument);
            if (it == pairs.end())
                throw std::invalid_argument("Instrument does not exist");
            pairs.erase(it);
        }
};
