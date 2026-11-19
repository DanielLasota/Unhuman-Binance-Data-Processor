#include "core/URLFactory.hpp"
#include "enums/AssetParams.hpp"
#include "enums/Market.hpp"
#include "enums/StreamType.hpp"

#include <cassert>
#include <stdexcept>
#include <tuple>


int main() {
    AssetParams ap{.market = Market::Spot, .streamType = StreamType::TradeStream, .pairs = {"BTCUSDT", "eThUsDt"}};

    assert(
        URLFactory::getStreamUrl(ap) ==
        "wss://stream.binance.com:443/stream?streams=btcusdt@trade/ethusdt@trade&timeUnit=microsecond"
    );

    ap.streamType = StreamType::DifferenceDepthStream;
    assert(
        URLFactory::getStreamUrl(ap) ==
        "wss://stream.binance.com:443/stream?streams=btcusdt@depth@100ms/ethusdt@depth@100ms&timeUnit=microsecond"
    );
    assert(
        URLFactory::getDifferenceDepthSnapshotUrl(ap) ==
        "https://api.binance.com/api/v3/depth?symbol=BTCUSDT&limit=5000"
    );
    assert(
        URLFactory::getDifferenceDepthSnapshotUrl(ap, 100) ==
        "https://api.binance.com/api/v3/depth?symbol=BTCUSDT&limit=100"
    );

    ap.market = Market::UsdMFutures;
    ap.streamType = StreamType::TradeStream;
    ap.pairs = {"BTCUSDT"};
    assert(URLFactory::getStreamUrl(ap) == "wss://fstream.binance.com/stream?streams=btcusdt@trade");
    assert(
        URLFactory::getDifferenceDepthSnapshotUrl(ap) ==
        "https://fapi.binance.com/fapi/v1/depth?symbol=BTCUSDT&limit=1000"
    );

    ap.market = Market::CoinMFutures;
    ap.pairs = {"BTCUSD_PERP"};
    assert(URLFactory::getStreamUrl(ap) == "wss://dstream.binance.com/stream?streams=btcusd_perp@trade");
    assert(
        URLFactory::getDifferenceDepthSnapshotUrl(ap) ==
        "https://dapi.binance.com/dapi/v1/depth?symbol=BTCUSD_PERP&limit=1000"
    );

    for (const auto &[market, pair, expected] :
         {std::tuple{Market::Spot, "btcusdt", "https://api.binance.com/api/v3/depth?symbol=BTCUSDT&limit=5000"},
          std::tuple{Market::Spot, "eThUsDt", "https://api.binance.com/api/v3/depth?symbol=ETHUSDT&limit=5000"},
          std::tuple{
              Market::UsdMFutures,
              "btcusdt",
              "https://fapi.binance.com/fapi/v1/depth?symbol=BTCUSDT&limit=1000"
          },
          std::tuple{
              Market::CoinMFutures,
              "btcusd_perp",
              "https://dapi.binance.com/dapi/v1/depth?symbol=BTCUSD_PERP&limit=1000"
          }}) {
        ap.market = market;
        ap.pairs = {pair};
        assert(URLFactory::getDifferenceDepthSnapshotUrl(ap) == expected);
        assert(ap.pairs.front() == pair);
    }

    ap.pairs.clear();
    bool thrown = false;
    try {
        URLFactory::getStreamUrl(ap);
    } catch (const std::invalid_argument &) {
        thrown = true;
    }
    assert(thrown);
}
