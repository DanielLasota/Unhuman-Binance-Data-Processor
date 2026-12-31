#include "core/EmergencySender.hpp"


EmergencySender::EmergencySender(const DataSinkCfg &cfg, const std::atomic<bool> &stopFlag, int retryIntervalSeconds):
    cfg(cfg),
    stopFlag(stopFlag),
    client(this->cfg),
    retryIntervalSeconds(retryIntervalSeconds) {
}

WorkerResult EmergencySender::run() {
    if (!pinThread(cfg.sCfg.downstreamCpu))
        return std::unexpected("Cannot pin EmergencySender");
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(cfg.sCfg.savePath) / "spool", error);
    if (error)
        return std::unexpected("Cannot create emergency spool");
    while (sleepWithFlagCheck(stopFlag, std::chrono::seconds(retryIntervalSeconds))) {
        if (auto result = flushZipDirOnce(); !result)
            return result;
    }
    return {};
}

WorkerResult EmergencySender::flushZipDirOnce() {
    std::error_code error;
    std::filesystem::directory_iterator it(std::filesystem::path(cfg.sCfg.savePath) / "spool", error);
    for (; !error && it != std::filesystem::directory_iterator{}; it.increment(error)) {
        if (stopFlag.load(std::memory_order_acquire))
            break;
        if (it->path().extension() != ".zip")
            continue;
        const auto status = it->symlink_status(error);
        if (error)
            break;
        if (!std::filesystem::is_regular_file(status))
            continue;
        if (client.uploadExistingFile(it->path(), stopFlag) && !std::filesystem::remove(it->path(), error))
            return std::unexpected("Cannot remove uploaded spool file");
    }
    if (error)
        return std::unexpected("Failed to read emergency spool");
    return {};
}
