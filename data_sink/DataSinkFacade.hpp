#pragma once

#include "enums/DataSinkCfg.hpp"
#include "core/QueueFeeder.hpp"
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
        void rethrowIfFailed() const;

    private:
        DataSinkCfg cfg;

        QueuePoolDataSink queuePool;
        SrbPool srbPool;
        std::unique_ptr<QueueFeeder> queueFeeder;

        std::unique_ptr<StreamService> streamSrv;
        std::unique_ptr<SnapshotSrv> snapshotSrv;
        std::unique_ptr<EmergencySender> emergencySender;

        std::thread t1;
        std::thread t2;
        std::thread t3;
        std::thread t4;

        std::atomic<bool> stopFlag{false};
        FailureState failure;
        mutable std::mutex lifecycle;
        std::atomic<bool> started{false};
};

std::unique_ptr<BinanceDataSink> launchDataSink(const DataSinkCfg &cfg);
