#include "core/EmergencySender.hpp"
#include "utils/Runtime.hpp"
#include <fstream>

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
        auto sidecar = entry.path().parent_path() / (entry.path().stem().string() + ".manifest.json");
        bool needsSidecar = entry.path().filename().string().find("_w") != std::string::npos;
        if (needsSidecar && !std::filesystem::exists(sidecar))
            continue;
        if (client.uploadExistingFile(entry.path(), &stopFlag) && (!needsSidecar || client.uploadExistingFile(sidecar, &stopFlag))) {
            std::ofstream manifest(std::filesystem::path(cfg.savePath) / "uploads.jsonl", std::ios::app);
            manifest.exceptions(std::ios::failbit | std::ios::badbit);
            manifest << "{\"object\":" << jsonQuote(entry.path().filename().string()) << ",\"state\":\"COMMITTED_OBJECT\",\"epochNs\":" << epochNs() << "}\n";
            manifest.flush();
            auto bytes = entry.file_size();
            if (std::filesystem::remove(entry.path()) && cfg.runtime.spoolBudget)
                cfg.runtime.spoolBudget->release(bytes);
            if (needsSidecar) {
                bytes = std::filesystem::file_size(sidecar);
                if (std::filesystem::remove(sidecar) && cfg.runtime.spoolBudget)
                    cfg.runtime.spoolBudget->release(bytes);
            }
        }
    }
}

void EmergencySender::stop() {
    stopFlag.store(true, std::memory_order_release);
}
