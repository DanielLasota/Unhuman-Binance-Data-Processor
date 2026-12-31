#include "data_sink/DataSinkFacade.hpp"
#include "core/Logo.hpp"
#include "core/Network.hpp"
#include <iostream>


std::unique_ptr<BinanceDataSink> launchDataSink(const DataSinkCfg &cfg) {
    auto _ = std::make_unique<BinanceDataSink>(cfg);
    _->run();
    return _;
}

BinanceDataSink::BinanceDataSink(const DataSinkCfg &cfg):
    cfg(cfg),
    qPool(cfg),
    srbPool(cfg) {
        if (const auto valid = this->cfg.validate(); !valid) {
            failure.fail(valid.error());
            return;
        }
        initializeNetwork();

        qFeeder = std::make_unique<QFeeder>(qPool, srbPool, this->cfg.sCfg.downstreamCpu);
        streamSrv = std::make_unique<StreamSrv>(this->cfg, qPool, stopFlag, srbPool, failure);
        dataCollector = std::make_unique<DataCollector>(this->cfg, qPool, collectorStopFlag);

        if (this->cfg.sCfg.snapshots && std::ranges::any_of(this->cfg.instruments.getMarkets(), [&](auto market) {
                return qPool.getQueue(market, StreamType::DifferenceDepthStream) != nullptr;
            }))
            snapshotSrv = std::make_unique<SnapshotSrv>(this->cfg, stopFlag);

        if (this->cfg.saveTarget == SaveTargetEnum::Backblaze)
            emergencySender =
                std::make_unique<EmergencySender>(this->cfg, stopFlag, this->cfg.sCfg.emergencyRetryIntervalS);

        if (this->cfg.sCfg.showLogo)
            std::cout << '\n' << unhumanArchiverLogo << '\n';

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
    started = true;
    if (failure.failed()) {
        requestStop();
        return;
    }
    if (!srbPool.ready()) {
        failure.fail("Unable to reserve ingress shared memory");
        stopFlag.store(true, std::memory_order_release);
        return;
    }
    pinThread(cfg.sCfg.downstreamCpu);

    auto guarded = [this](auto task) {
        try {
            task();
        } catch (...) {
            failure.capture();
            stopFlag.store(true, std::memory_order_release);
        }
    };

    try {
        t1 = std::thread([this, guarded] {
            guarded([this] {
                dataCollector->run();
            });
        });

        t2 = std::thread([this, guarded] {
            guarded([this] {
                qFeeder->run();
            });
        });

        t3 = std::thread([this, guarded] {
            guarded([this] {
                streamSrv->run();
            });
        });

        if (snapshotSrv)
            t4 = std::thread([this, guarded] {
                guarded([this] {
                    snapshotSrv->run();
                });
            });

        if (emergencySender)
            t5 = std::thread([this, guarded] {
                guarded([this] {
                    emergencySender->run();
                });
            });

    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
        if (!t3.joinable())
            for (auto &[key, srb] : srbPool.srbPool)
                srb.close();
        throw;
    }
}

void BinanceDataSink::stop() {
    const std::lock_guard lock(lifecycle);
    if (!started)
        return;
    stopFlag.store(true, std::memory_order_release);

    if (t3.joinable())
        t3.join();
    if (t4.joinable())
        t4.join();
    if (t2.joinable())
        t2.join();
    collectorStopFlag.store(true, std::memory_order_release);
    if (t1.joinable())
        t1.join();
    if (t5.joinable())
        t5.join();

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
