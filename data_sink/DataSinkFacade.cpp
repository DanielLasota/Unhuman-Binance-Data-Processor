#include "data_sink/DataSinkFacade.hpp"
#include "core/Logo.hpp"
#include "core/Network.hpp"
#include <iostream>


BinanceDataSink::BinanceDataSink(const DataSinkCfg &cfg):
    cfg(cfg),
    queuePool(cfg),
    srbPool(cfg.runtimeCfg) {
        this->cfg.validate();
        initializeNetwork();

        queueFeeder = std::make_unique<QueueFeeder>(queuePool, srbPool, this->cfg.runtimeCfg);
        streamSrv = std::make_unique<StreamService>(this->cfg, queuePool, stopFlag, srbPool, failure);

        if (this->cfg.saveTarget == SaveTargetEnum::Backblaze)
            emergencySender =
                std::make_unique<EmergencySender>(this->cfg, stopFlag, this->cfg.runtimeCfg.retryIntervalSeconds);

        dataCollector = std::make_unique<DataCollector>(this->cfg, queuePool, collectorStopFlag);
        snapshotSrv = std::make_unique<SnapshotSrv>(this->cfg, stopFlag);

        if (this->cfg.showLogo)
            std::cout << '\n' << binanceArchiverLogo << '\n';

        std::cout << "Cfg:\n" << this->cfg.prettyPrint() << '\n';
    }

    BinanceDataSink::~BinanceDataSink() {
        try {
            stop();
        } catch (...) {
        }
}

void BinanceDataSink::run() {
    const std::lock_guard lock(lifecycle);
    if (started)
        throw std::logic_error("BinanceDataSink can only be started once");
    pinThread(cfg.runtimeCfg.downstreamCpu, cfg.runtimeCfg.pinThreads);
    started = true;

    auto guarded = [this](auto task) {
        try {
            task();
        } catch (...) {
            failure.capture();
            stopFlag.store(true, std::memory_order_release);
        }
    };

    try {
        t5 = std::thread([this, guarded] {
            guarded([this] {
                dataCollector->run();
            });
        });

        t2 = std::thread([this, guarded] {
            guarded([this] {
                queueFeeder->run();
            });
        });

        t1 = std::thread([this, guarded] {
            guarded([this] {
                streamSrv->run();
            });
        });

        t3 = std::thread([this, guarded] {
            guarded([this] {
                snapshotSrv->run();
            });
        });

        if (emergencySender)
            t4 = std::thread([this, guarded] {
                guarded([this] {
                    emergencySender->run();
                });
            });

    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
        if (!t1.joinable())
            for (auto *srb : srbPool.srbs)
                srb->producerDone.store(true, std::memory_order_release);
        throw;
    }
}

void BinanceDataSink::stop() {
    const std::lock_guard lock(lifecycle);
    if (!started)
        return;
    stopFlag.store(true, std::memory_order_release);

    if (t1.joinable())
        t1.join();
    if (t3.joinable())
        t3.join();
    if (t2.joinable())
        t2.join();
    collectorStopFlag.store(true, std::memory_order_release);
    if (t5.joinable())
        t5.join();
    if (t4.joinable())
        t4.join();

    failure.rethrow();
}

void BinanceDataSink::requestStop() noexcept {
    stopFlag.store(true, std::memory_order_release);
}

bool BinanceDataSink::isRunning() const {
    return started && !stopFlag.load(std::memory_order_acquire);
}

void BinanceDataSink::rethrowIfFailed() const {
    failure.rethrow();
}

std::unique_ptr<BinanceDataSink> launchDataSink(const DataSinkCfg &cfg) {
    auto sink = std::make_unique<BinanceDataSink>(cfg);
    sink->run();
    return sink;
}
