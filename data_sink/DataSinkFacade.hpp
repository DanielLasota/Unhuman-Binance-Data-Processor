#pragma once

#include "enums/DataSinkCfg.hpp"
#include "core/QFeeder.hpp"
#include "core/DataCollector.hpp"
#include "core/StreamSrv.hpp"
#include "core/SnapshotSrv.hpp"
#include "core/EmergencySender.hpp"
#include <memory>
#include <mutex>
#include <pthread.h>


class BinanceDataSink {
    public:
        explicit BinanceDataSink(const DataSinkCfg &cfg);
        ~BinanceDataSink();

        void run();
        void stop();
        void requestStop() noexcept;
        bool isRunning() const;
        std::string error() const;

    private:
        FailureState failure;
        DataSinkCfg cfg;

        QPool qPool;
        SrbPool srbPool;
        std::unique_ptr<QFeeder> qFeeder;
        std::unique_ptr<DataCollector> dataCollector;
        std::unique_ptr<StreamSrv> streamSrv;
        std::unique_ptr<SnapshotSrv> snapshotSrv;
        std::unique_ptr<EmergencySender> emergencySender;

        template <auto service> bool launch(pthread_t &thread);

        pthread_t collectorThread{};
        pthread_t feederThread{};
        pthread_t streamThread{};
        pthread_t snapshotThread{};
        pthread_t emergencyThread{};

        std::atomic<bool> stopFlag{false};
        std::atomic<bool> collectorStopFlag{false};
        mutable std::mutex lifecycle;
        std::atomic<bool> started{false};
};

std::unique_ptr<BinanceDataSink> launchDataSink(const DataSinkCfg &cfg);
