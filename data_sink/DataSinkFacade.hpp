#pragma once

#include "enums/DataSinkCfg.hpp"
#include "core/QFeeder.hpp"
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
        void rethrowIfFailed() const;
        void sampleIngress() const noexcept;

    private:
        DataSinkCfg cfg;

        QPool qPool;
        SrbPool srbPool;
        std::unique_ptr<QFeeder> qFeeder;
        std::unique_ptr<DataCollector> dataCollector;
        std::unique_ptr<StreamSrv> streamSrv;
        std::unique_ptr<SnapshotSrv> snapshotSrv;
        std::unique_ptr<EmergencySender> emergencySender;

        std::thread t1;
        std::thread t2;
        std::thread t3;
        std::thread t4;
        std::thread t5;

        std::atomic<bool> stopFlag{false};
        std::atomic<bool> collectorStopFlag{false};
        FailureState failure;
        mutable std::mutex lifecycle;
        std::atomic<bool> started{false};
};

std::unique_ptr<BinanceDataSink> launchDataSink(const DataSinkCfg &cfg);
