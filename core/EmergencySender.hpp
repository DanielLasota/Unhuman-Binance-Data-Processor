#pragma once

#include "core/DataWriter.hpp"
#include <atomic>
#include <chrono>
#include <map>

class EmergencySender {
public:
    EmergencySender(
        const DataSinkCfg &cfg,
        std::atomic<bool> &stopFlag,
        int retryIntervalSeconds = 3600
    );
    void start();
    void stop();
    void flushZipDirOnce();

private:
    DataSinkCfg cfg;
    std::atomic<bool> &stopFlag;
    DataWriter client;
    int retryIntervalSeconds;
    std::map<std::filesystem::path, std::chrono::steady_clock::time_point> retries;
};
