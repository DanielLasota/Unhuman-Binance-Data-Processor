#include "core/EmergencySender.hpp"
#include "utils/Runtime.hpp"


EmergencySender::EmergencySender(DataSinkCfg &cfg, std::atomic<bool> &stopFlag, int retryIntervalSeconds):
    cfg(cfg),
    stopFlag(stopFlag),
    client(cfg),
    retryIntervalSeconds(retryIntervalSeconds) {
    if (!cfg.runtimeCfg.spoolBudget)
        cfg.runtimeCfg.spoolBudget =
            std::make_shared<SpoolBudget>(std::filesystem::path(cfg.savePath) / "spool", cfg.runtimeCfg.maxSpoolBytes);
    this->cfg.runtimeCfg.spoolBudget = cfg.runtimeCfg.spoolBudget;
}

void EmergencySender::run() {
    pinThread(cfg.runtimeCfg.downstreamCpu, cfg.runtimeCfg.pinThreads);
    while (sleepWithFlagCheck(stopFlag, std::chrono::seconds(retryIntervalSeconds))) {
        flushZipDirOnce();
    }
    client.stop();
}

void EmergencySender::flushZipDirOnce() {
    for (const auto &entry : std::filesystem::directory_iterator(std::filesystem::path(cfg.savePath) / "spool")) {
        if (stopFlag.load(std::memory_order_acquire))
            break;
        if (!entry.is_regular_file() || entry.path().extension() != ".zip")
            continue;
        if (client.uploadExistingFile(entry.path(), &stopFlag)) {
            const auto bytes = entry.file_size();
            if (std::filesystem::remove(entry.path()) && cfg.runtimeCfg.spoolBudget)
                cfg.runtimeCfg.spoolBudget->release(bytes);
        }
    }
}

void EmergencySender::stop() const {
    stopFlag.store(true, std::memory_order_release);
}
