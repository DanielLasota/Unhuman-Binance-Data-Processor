#include "core/EmergencySender.hpp"
#include "utils/Runtime.hpp"

EmergencySender::EmergencySender(
    const DataSinkCfg &cfg,
    std::atomic<bool> &stopFlag,
    int retryIntervalSeconds
)
    : cfg(cfg),
      stopFlag(stopFlag),
      client(cfg),
      retryIntervalSeconds(retryIntervalSeconds) {
    std::filesystem::create_directories(std::filesystem::path(cfg.savePath) / "spool");
}

void EmergencySender::run() {
    pinThread(cfg.runtime.downstreamCpu, cfg.runtime.pinThreads);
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
            auto bytes = entry.file_size();
            if (std::filesystem::remove(entry.path()) && cfg.runtime.spoolBudget)
                cfg.runtime.spoolBudget->release(bytes);
        }
    }
}

void EmergencySender::stop() {
    stopFlag.store(true, std::memory_order_release);
}
