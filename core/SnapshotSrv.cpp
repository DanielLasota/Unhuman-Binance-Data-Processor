#include "core/SnapshotSrv.hpp"
#include "core/Network.hpp"
#include "core/URLFactory.hpp"
#include "utils/FileUtils.hpp"
#include <iostream>
#include <simdjson.h>


SnapshotSrv::SnapshotSrv(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag):
    cfg(cfg),
    stopFlag(stopFlag) {
}

std::uint64_t SnapshotSrv::calcNextSnapshotTime() const {
    const auto currentTimeS = (epochNs() + 500000000) / 1000000000;
    const auto nextMidnightUtcEpochSeconds = currentTimeS / 86400 * 86400 + 86400 + 10;
    const auto nextPlannedTsOfFetch = currentTimeS + cfg.time.snapshotIntervalSeconds;
    return nextPlannedTsOfFetch > nextMidnightUtcEpochSeconds - 60 ? nextMidnightUtcEpochSeconds : nextPlannedTsOfFetch;
}

void SnapshotSrv::run() {
    pinThread(cfg.sCfg.downstreamCpu);
    if (!cfg.sCfg.snapshots)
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

std::string SnapshotSrv::requestSnapshotWithTimestamps(const AssetParams &ap) const {
    auto url = URLFactory::getDifferenceDepthSnapshotUrl(ap);
    auto requestTs = roundEpochNsToMs(epochNs());
    auto resp = httpRequest(url, "GET", {}, {}, cfg.sCfg.caFile, 10, {}, {}, &stopFlag, cfg.sCfg.snapshotNic);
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
        writerCfg.sCfg.savePath = (std::filesystem::path(cfg.sCfg.savePath) / "spool").string();
    }
    DataWriter dataWriter(writerCfg);
    for (auto market : cfg.instruments.getMarkets()) {
        if (!std::ranges::contains(cfg.instruments.getStreamTypes(market), StreamType::DifferenceDepthStream))
            continue;
        for (const auto &p : cfg.instruments.getPairs(market)) {
            if (stopFlag.load(std::memory_order_acquire))
                return;
            AssetParams ap{market, StreamType::DepthSnapshot, {p}, {}};
            std::string data;
            try {
                data = requestSnapshotWithTimestamps(ap);
            } catch (const std::exception &error) {
                if (!stopFlag.load())
                    std::cout << "Snapshot download failed: " << error.what() << '\n';
                continue;
            }
            auto fName = getBaseOfBlobFileName(ap);
            dataWriter.saveData(data, writerCfg.sCfg.savePath, fName);
        }
    }
}
