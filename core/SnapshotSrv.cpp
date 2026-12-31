#include "core/SnapshotSrv.hpp"
#include "core/Network.hpp"
#include "core/URLFactory.hpp"
#include "core/QPool.hpp"
#include "utils/FileUtils.hpp"
#include <iostream>
#include <simdjson.h>


SnapshotSrv::SnapshotSrv(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag, QPool &qPool):
    cfg(cfg),
    stopFlag(stopFlag),
    qPool(qPool) {
}

std::uint64_t SnapshotSrv::calcNextSnapshotTime() const {
    const auto currentTimeS = (epochNs() + 500000000) / 1000000000;
    const auto nextMidnightUtcEpochSeconds = currentTimeS / 86400 * 86400 + 86400 + 10;
    const auto nextPlannedTsOfFetch = currentTimeS + cfg.time.snapshotIntervalSeconds;
    return nextPlannedTsOfFetch > nextMidnightUtcEpochSeconds - 60 ? nextMidnightUtcEpochSeconds : nextPlannedTsOfFetch;
}

WorkerResult SnapshotSrv::run() {
    if (!pinThread(cfg.sCfg.downstreamCpu))
        return std::unexpected("Cannot pin SnapshotSrv");
    if (!cfg.sCfg.snapshots)
        return {};
    auto nextSnapshotTime = calcNextSnapshotTime();
    while (!stopFlag.load(std::memory_order_acquire)) {
        const bool scheduled = (epochNs() + 500000000) / 1000000000 >= nextSnapshotTime;
        if (auto result = fetchAndSaveSnapshots(scheduled); !result)
            return result;
        if (scheduled)
            nextSnapshotTime = calcNextSnapshotTime();
        if (!sleepWithFlagCheck(stopFlag, std::chrono::seconds(1)))
            break;
    }
    return {};
}

std::expected<std::string, std::string>
SnapshotSrv::requestSnapshotWithTimestamps(const AssetParams &ap, std::uint64_t &id) {
    auto url = URLFactory::getDifferenceDepthSnapshotUrl(ap);
    int wait{};
    auto requestTs = roundEpochNsToMs(epochNs());
    auto resp =
        httpRequest(cfg.sCfg.nonDpdkNic.address, url, "GET", {}, {}, cfg.sCfg.caFile, 10, {}, {}, &stopFlag, &wait);
    auto recvTs = roundEpochNsToMs(epochNs());
    if (wait)
        retryAfter = std::chrono::steady_clock::now() + std::chrono::seconds(wait);
    if (!resp)
        return std::unexpected(resp.error());
    simdjson::dom::parser parser;
    auto document = parser.parse(resp->body);
    if (document["lastUpdateId"].get_uint64().get(id))
        return std::unexpected("Snapshot has no valid lastUpdateId");
    for (const auto *side : {"bids", "asks"}) {
        simdjson::dom::array levels;
        if (document[side].get_array().get(levels))
            return std::unexpected("Snapshot missing price levels");
        for (const auto level : levels) {
            simdjson::dom::array entry;
            if (level.get_array().get(entry) || entry.size() != 2 || !entry.at(0).is_string() ||
                !entry.at(1).is_string())
                return std::unexpected("Invalid snapshot price level");
        }
    }
    auto end = resp->body.find_last_not_of(" \t\r\n");
    if (end == std::string::npos || resp->body[end] != '}')
        return std::unexpected("Snapshot is not an object");
    resp->body.insert(end, ",\"_rq\":" + std::to_string(requestTs) + ",\"_rc\":" + std::to_string(recvTs));
    return std::move(resp->body);
}

WorkerResult SnapshotSrv::fetchAndSaveSnapshots(bool scheduled) {
    const auto dir = cfg.saveTarget == SaveTargetEnum::Backblaze
        ? (std::filesystem::path(cfg.sCfg.savePath) / "spool").string()
        : cfg.sCfg.savePath;
    DataWriter writer(cfg);
    for (auto market : cfg.instruments.getMarkets()) {
        if (!std::ranges::contains(cfg.instruments.getStreamTypes(market), StreamType::DifferenceDepthStream))
            continue;
        for (const auto &pair : cfg.instruments.getPairs(market)) {
            if (stopFlag.load(std::memory_order_acquire) || std::chrono::steady_clock::now() < retryAfter)
                return {};
            auto &sequence = qPool.continuity.at(market).at(pair);
            const bool repair = sequence.beginSnapshot();
            if (!repair && !scheduled)
                continue;
            if (!scheduled) {
                const auto now = std::chrono::steady_clock::now();
                if (nextRepair > now &&
                    !sleepWithFlagCheck(stopFlag, std::chrono::ceil<std::chrono::milliseconds>(nextRepair - now)))
                    return {};
                nextRepair = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            }
            AssetParams ap{market, StreamType::DepthSnapshot, {pair}, {}};
            std::uint64_t id{};
            auto data = requestSnapshotWithTimestamps(ap, id);
            if (!data) {
                if (repair)
                    sequence.finishSnapshot(std::nullopt);
                if (!stopFlag.load())
                    std::cout << "Snapshot download failed for " << pair << " (" << data.error() << ")\n";
                continue;
            }
            const auto name = getBaseOfBlobFileName(ap);
            auto &last = lastFileNames[{market, pair}];
            if (last == name || !writer.saveData(*data, dir, name))
                return std::unexpected("Failed to publish unique snapshot " + name);
            last = name;
            if (repair)
                sequence.finishSnapshot(id);
        }
    }
    return {};
}
