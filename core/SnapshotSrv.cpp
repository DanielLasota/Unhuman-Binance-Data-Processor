#include "core/SnapshotSrv.hpp"
#include "core/Network.hpp"
#include "core/URLFactory.hpp"
#include "utils/FileUtils.hpp"
#include <simdjson.h>

SnapshotSrv::SnapshotSrv(
    const DataSinkCfg &cfg,
    std::atomic<bool> &stopFlag,
    std::function<void(std::string_view)> globalQueue
)
    : cfg(cfg),
      stopFlag(stopFlag),
      globalQueue(std::move(globalQueue)) {
}

std::uint64_t SnapshotSrv::calcNextSnapshotTime() const {
    auto currentTimeS = (epochNs() + 500000000) / 1000000000;
    auto nextMidnightUtcEpochSeconds = currentTimeS / 86400 * 86400 + 86400 + 10;
    auto nextPlannedTimestampOfFetch = currentTimeS + cfg.time.snapshotIntervalSeconds;
    return nextPlannedTimestampOfFetch > nextMidnightUtcEpochSeconds - 60 ? nextMidnightUtcEpochSeconds : nextPlannedTimestampOfFetch;
}

void SnapshotSrv::run() {
    pinThread(cfg.runtime.downstreamCpu, cfg.runtime.pinThreads);
    if (!cfg.runtime.snapshots || (cfg.saveTarget == SaveTargetEnum::ListenOnlyForTestPurposes && !globalQueue))
        return;
    auto nextSnapshotTime = calcNextSnapshotTime();
    while (!stopFlag.load(std::memory_order_acquire)) {
        auto currentTimeS = (epochNs() + 500000000) / 1000000000;
        if (currentTimeS < nextSnapshotTime) {
            if (!sleepWithFlagCheck(stopFlag, std::chrono::seconds(1)))
                break;
            continue;
        }
        fetchAndSaveSnapshots();
        nextSnapshotTime = calcNextSnapshotTime();
    }
}

std::string SnapshotSrv::requestSnapshotWithTimestamps(
    const AssetParams &ap
) {
    auto url = cfg.runtime.snapshotUrls[static_cast<std::size_t>(ap.market) - 1];
    if (url.empty())
        url = URLFactory::getDifferenceDepthSnapshotUrl(ap);
    else
        url += (url.find('?') == std::string::npos ? "?symbol=" : "&symbol=") + urlEncode(ap.pairs.at(0));
    auto requestTs = roundEpochNsToMs(epochNs());
    auto resp = httpRequest(url, "GET", {}, {}, cfg.runtime.caFile, 10, {}, {}, &stopFlag);
    auto recvTs = roundEpochNsToMs(epochNs());
    simdjson::dom::parser parser;
    auto document = parser.parse(resp.body).value();
    std::uint64_t lastUpdateId = document["lastUpdateId"].get_uint64();
    static_cast<void>(lastUpdateId);
    auto end = resp.body.find_last_not_of(" \t\r\n");
    if (end == std::string::npos || resp.body[end] != '}')
        throw std::runtime_error("Snapshot is not an object");
    resp.body.insert(end, ",\"_rq\":" + std::to_string(requestTs) + ",\"_rc\":" + std::to_string(recvTs));
    return resp.body;
}

void SnapshotSrv::fetchAndSaveSnapshots() {
    DataSinkCfg writerCfg = cfg;
    if (writerCfg.saveTarget == SaveTargetEnum::Backblaze) {
        writerCfg.saveTarget = SaveTargetEnum::Zip;
        writerCfg.savePath = (std::filesystem::path(cfg.savePath) / "spool").string();
    }
    DataWriter dataWriter(writerCfg);
    for (auto market : cfg.instruments.getMarkets()) {
        for (const auto &p : cfg.instruments.getPairs(market)) {
            if (stopFlag.load(std::memory_order_acquire))
                return;
            AssetParams ap{market, StreamType::DepthSnapshot, {p}, {}};
            std::string data;
            try {
                data = requestSnapshotWithTimestamps(ap);
            } catch (const std::exception &error) {
                if (!stopFlag.load())
                    logMessage(std::string("Snapshot download failed: ") + error.what(), LogLevel::Error, "_snapshot_srv");
                continue;
            }
            auto fName = getBaseOfBlobFileName(ap);
            if (globalQueue)
                globalQueue(data);
            else
                dataWriter.saveData(data, writerCfg.savePath, fName);
        }
    }
}

void SnapshotSrv::stop() {
    stopFlag.store(true, std::memory_order_release);
}
