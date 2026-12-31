#include "core/DataCollector.hpp"
#include "core/DataWriter.hpp"
#include "core/QPool.hpp"
#include "utils/FileUtils.hpp"
#include "utils/Runtime.hpp"
#include <simdjson.h>
#include <format>
#include <iostream>
#include <thread>
#include <tuple>


namespace {
bool observe(
    Continuity &sequence,
    Market market,
    const std::string &pair,
    StreamType type,
    simdjson::dom::element data,
    bool snapshots
) {
    std::uint64_t first{}, last{}, previous{};
    if (type == StreamType::TradeStream) {
        if (data["t"].get_uint64().get(last))
            return false;
        const auto before = sequence.lastTrade;
        if (!sequence.trade(last))
            std::cout << std::format(
                             "Trade ID discontinuity {} {} previous={} current={}\n",
                             toString(market),
                             pair,
                             *before,
                             last
                         )
                      << std::flush;
        return true;
    }
    if (data["U"].get_uint64().get(first) || data["u"].get_uint64().get(last) || first > last ||
        (market == Market::UsdMFutures && data["pu"].get_uint64().get(previous)))
        return false;
    const auto before = sequence.lastDepth;
    switch (sequence.depth(market, first, last, previous, snapshots)) {
        case Continuity::Result::Gap:
            std::cout << std::format(
                             "Depth discontinuity {} {} last={} U={} u={} pu={} snapshots={}\n",
                             toString(market),
                             pair,
                             *before,
                             first,
                             last,
                             previous,
                             snapshots
                         )
                      << std::flush;
            break;
        case Continuity::Result::Stale:
            std::cout << std::format("Stale snapshot {} {}, retry requested\n", toString(market), pair) << std::flush;
            break;
        case Continuity::Result::Recovered:
            std::cout << std::format("Snapshot bridge {} {} U={} u={}\n", toString(market), pair, first, last)
                      << std::flush;
            break;
        case Continuity::Result::Continuous:
            break;
    }
    return true;
}
}

DataCollector::DataCollector(const DataSinkCfg &cfg, QPool &qPool, const std::atomic<bool> &stopFlag):
    cfg(cfg),
    qPool(qPool),
    stopFlag(stopFlag) {
}

WorkerResult DataCollector::run() {
    if (!pinThread(cfg.sCfg.downstreamCpu))
        return std::unexpected("Cannot pin DataCollector");
    DataWriter dataWriter(cfg);
    const auto dir = cfg.saveTarget == SaveTargetEnum::Backblaze
        ? (std::filesystem::path(cfg.sCfg.savePath) / "spool").string()
        : cfg.sCfg.savePath;
    std::map<std::tuple<Market, StreamType, std::string>, std::string> lastFileNames;
    std::chrono::sys_seconds lastSave{};
    simdjson::dom::parser parser;
    bool running;
    do {
        running = sleepWithFlagCheck(stopFlag, std::chrono::seconds(cfg.time.fileDurationSeconds));
        std::map<std::tuple<Market, StreamType, std::string>, std::string> buffers;
        std::size_t charge{};
        for (auto &[key, queue] : qPool.qLookup) {
            auto &sequences = qPool.continuity.at(key.first);
            const bool valid = std::visit(
                [&](auto &q) {
                    for (auto remaining = q.qsize(); remaining > 0; --remaining) {
                        auto msg = q.getNowait(&charge);
                        auto document = parser.parse(msg);
                        simdjson::dom::element event;
                        std::string_view name;
                        if (document["stream"].get_string().get(name) || document["data"].get(event))
                            return false;
                        const auto separator = name.find('@');
                        const auto suffix = key.second == StreamType::TradeStream ? "@trade" : "@depth@100ms";
                        if (separator == name.npos || name.substr(separator) != suffix)
                            return false;
                        const auto it = sequences.find(name.substr(0, separator));
                        if (it == sequences.end() ||
                            !observe(it->second, key.first, it->first, key.second, event, cfg.sCfg.snapshots))
                            return false;
                        auto &data = buffers[{key.first, key.second, it->first}];
                        data += data.empty() ? "[" : ",";
                        data += msg;
                    }
                    return true;
                },
                queue
            );
            if (!valid)
                return std::unexpected("Invalid or unconfigured market data stream");
        }
        if (!running && !buffers.empty()) {
            const auto now = std::chrono::system_clock::now();
            if (std::chrono::floor<std::chrono::seconds>(now) == lastSave)
                std::this_thread::sleep_for(lastSave + std::chrono::seconds(1) - now);
        }
        for (auto &[key, data] : buffers) {
            const auto &[market, streamType, pair] = key;
            auto fName = getBaseOfBlobFileName({market, streamType, {pair}, {}});
            if (lastFileNames[key] == fName)
                return std::unexpected("Archive already exists " + fName);
            data += ']';
            if (!dataWriter.saveData(data, dir, fName))
                return std::unexpected("Failed to save archive " + fName);
            lastFileNames[key] = std::move(fName);
        }
        if (!buffers.empty())
            lastSave = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
        buffers.clear();
        qPool.released.fetch_add(charge, std::memory_order_release);
    } while (running);
    return {};
}
