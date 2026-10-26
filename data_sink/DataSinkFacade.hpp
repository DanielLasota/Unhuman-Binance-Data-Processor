#pragma once

#include "enums/DataSinkCfg.hpp"
#include "core/DataCollector.hpp"
#include "core/StreamSrv.hpp"
#include "core/SnapshotSrv.hpp"
#include "core/EmergencySender.hpp"
#include <functional>
#include <memory>
#include <mutex>
#include <thread>


class BinanceDataSink {
public:
    explicit BinanceDataSink(
        const DataSinkCfg &cfg,
        std::function<void(std::string_view)> observer = {}
    );
    ~BinanceDataSink();

    void run();
    void stop();
    void requestStop() noexcept;
    bool isRunning() const;
    std::string status() const;
    void rethrowIfFailed() const;
    void updateSubscriptions(
        const std::string &action,
        Market market,
        const std::string &pair
    );

private:
    DataSinkCfg cfg;
    std::atomic<bool> stopFlag{false};
    std::atomic<bool> uploaderStopFlag{false};
    QueueFlagsPool qfp;
    Channels channels;
    FailureState failure;
    std::unique_ptr<DataCollector> dataCollector;
    std::unique_ptr<StreamService> streamSrv;
    std::unique_ptr<SnapshotSrv> snapshotSrv;
    std::unique_ptr<EmergencySender> emergencySender;
    std::thread p1;
    std::thread p2;
    std::thread p3;
    std::thread p4;
    mutable std::mutex lifecycle;
    std::atomic<bool> started{false};
};

std::unique_ptr<BinanceDataSink> launchDataSink(const DataSinkCfg &cfg);
