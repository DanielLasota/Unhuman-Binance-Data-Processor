#include "core/DataCollector.hpp"
#include "core/DataWriter.hpp"
#include "core/QueuePool.hpp"
#include "utils/FileUtils.hpp"
#include "utils/Runtime.hpp"
#include <tuple>


DataCollector::DataCollector(const DataSinkCfg &cfg, QueuePoolDataSink &queuePool, const std::atomic<bool> &stopFlag):
    cfg(cfg),
    queuePool(queuePool),
    stopFlag(stopFlag) {
}

void DataCollector::run() {
    pinThread(cfg.runtimeCfg.downstreamCpu, cfg.runtimeCfg.pinThreads);
    DataWriter dataWriter(cfg);
    const auto dir = cfg.saveTarget == SaveTargetEnum::Backblaze
        ? (std::filesystem::path(cfg.savePath) / "spool").string()
        : cfg.savePath;
    std::map<std::tuple<Market, StreamType, std::string>, std::string> lastFileNames;
    bool running;

    do {
        running = sleepWithFlagCheck(stopFlag, std::chrono::seconds(cfg.time.fileDurationSeconds));
        std::map<std::tuple<Market, StreamType, std::string>, std::string> buffers;

        for (const auto &[key, queue] : queuePool.queueLookup) {
            std::visit(
                [&](auto *q) {
                    for (auto remaining = q->qsize(); remaining > 0; --remaining) {
                        auto msg = q->getNowait();
                        auto pair = streamName(msg);
                        pair = pair.substr(0, pair.find('@'));
                        auto &data = buffers[{key.first, key.second, pair}];
                        data += data.empty() ? "[" : ",";
                        data += msg;
                    }
                },
                queue
            );
        }

        for (auto &[key, data] : buffers) {
            const auto &[market, streamType, pair] = key;
            auto fName = getBaseOfBlobFileName({market, streamType, {pair}, {}});
            if (lastFileNames[key] == fName)
                throw std::runtime_error("Archive already exists");
            data += ']';
            dataWriter.saveData(data, dir, fName);
            lastFileNames[key] = std::move(fName);
        }
    } while (running);
}
