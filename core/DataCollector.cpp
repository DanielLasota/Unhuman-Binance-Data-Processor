#include "core/DataCollector.hpp"
#include "core/DataWriter.hpp"
#include "core/QPool.hpp"
#include "utils/FileUtils.hpp"
#include "utils/Runtime.hpp"
#include <tuple>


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
    bool running;

    do {
        running = sleepWithFlagCheck(stopFlag, std::chrono::seconds(cfg.time.fileDurationSeconds));
        std::map<std::tuple<Market, StreamType, std::string>, std::string> buffers;

        for (auto &[key, queue] : qPool.qLookup) {
            const bool valid = std::visit(
                [&](auto &q) {
                    for (auto remaining = q.qsize(); remaining > 0; --remaining) {
                        auto msg = q.getNowait();
                        auto pair = streamName(msg);
                        const auto separator = pair.find('@');
                        if (separator == std::string::npos)
                            return false;
                        pair.resize(separator);
                        if (!std::ranges::contains(cfg.instruments.getPairs(key.first), pair))
                            return false;
                        auto &data = buffers[{key.first, key.second, pair}];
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
    } while (running);
    return {};
}
