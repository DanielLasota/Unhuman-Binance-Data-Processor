#include "core/EmergencySender.hpp"
#include "utils/Runtime.hpp"


EmergencySender::EmergencySender(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag, int retryIntervalSeconds):
    cfg(cfg),
    stopFlag(stopFlag),
    client(cfg),
    retryIntervalSeconds(retryIntervalSeconds) {
    std::filesystem::create_directories(std::filesystem::path(cfg.runtimeCfg.savePath) / "spool");
}

void EmergencySender::run() {
    pinThread(cfg.runtimeCfg.downstreamCpu);
    while (sleepWithFlagCheck(stopFlag, std::chrono::seconds(retryIntervalSeconds))) {
        flushZipDirOnce();
    }
    client.stop();
}

void EmergencySender::flushZipDirOnce() {
    for (const auto &entry :
         std::filesystem::directory_iterator(std::filesystem::path(cfg.runtimeCfg.savePath) / "spool")) {
        if (stopFlag.load(std::memory_order_acquire))
            break;
        if (!entry.is_regular_file() || entry.path().extension() != ".zip")
            continue;
        if (client.uploadExistingFile(entry.path(), &stopFlag))
            std::filesystem::remove(entry.path());
    }
}
