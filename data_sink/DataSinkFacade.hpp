#pragma once

#include "enums/DataSinkCfg.hpp"
#include "core/DataCollector.hpp"
#include "core/StreamSrv.hpp"
#include "core/SnapshotSrv.hpp"
#include "core/EmergencySender.hpp"
#include <memory>
#include <mutex>
#include <thread>


class BinanceDataSink {
    public:
        explicit BinanceDataSink(const DataSinkCfg &cfg);
        ~BinanceDataSink();

        void run();
        void stop();
        void requestStop() noexcept;
        bool isRunning() const;
        std::string status() const;
        void rethrowIfFailed() const;

    private:
        DataSinkCfg cfg;
        std::atomic<bool> stopFlag{false};
        std::atomic<bool> uploaderStopFlag{false};
        QueuePoolDataSink queuePool;
        SrbPool srbPool;
        FailureState failure;
        std::unique_ptr<DataCollector> dataCollector;
        std::unique_ptr<StreamService> streamSrv;
        std::unique_ptr<SnapshotSrv> snapshotSrv;
        std::unique_ptr<EmergencySender> emergencySender;

        std::thread t1;
        std::thread t2;
        std::thread t3;
        std::thread t4;

        mutable std::mutex lifecycle;
        std::atomic<bool> started{false};
};

std::unique_ptr<BinanceDataSink> launchDataSink(const DataSinkCfg &cfg);
