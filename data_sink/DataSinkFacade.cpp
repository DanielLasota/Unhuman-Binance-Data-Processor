#include "data_sink/DataSinkFacade.hpp"
#include "core/Logo.hpp"
#include "core/Network.hpp"
#include <iostream>


std::unique_ptr<BinanceDataSink> launchDataSink(const DataSinkCfg &cfg) {
    auto sink = std::make_unique<BinanceDataSink>(cfg);
    sink->run();
    return sink;
}

BinanceDataSink::BinanceDataSink(const DataSinkCfg &cfg):
    cfg([&] {
        auto settings = cfg;
        if (auto valid = settings.validate(); !valid) {
            failure.fail(std::move(valid.error()));
            return DataSinkCfg{};
        }
        return settings;
    }()),
    qPool(this->cfg),
    srbPool(this->cfg) {
    if (failure.failed())
        return;
    if (!initializeNetwork()) {
        failure.fail("Cannot initialize libcurl");
        return;
    }

    qFeeder = std::make_unique<QFeeder>(qPool, srbPool, this->cfg.sCfg.getQFeederCpu(), stopFlag);
    streamSrv = std::make_unique<StreamSrv>(this->cfg, qPool, stopFlag, srbPool, failure);
    dataCollector = std::make_unique<DataCollector>(this->cfg, qPool, collectorStopFlag);

    if (this->cfg.sCfg.snapshots && std::ranges::any_of(this->cfg.instruments.getMarkets(), [&](auto market) {
            return qPool.getQueue(market, StreamType::DifferenceDepthStream) != nullptr;
        }))
        snapshotSrv = std::make_unique<SnapshotSrv>(this->cfg, stopFlag, qPool);

    if (this->cfg.saveTarget == SaveTargetEnum::Backblaze)
        emergencySender =
            std::make_unique<EmergencySender>(this->cfg, stopFlag, this->cfg.sCfg.emergencyRetryIntervalS);

    if (this->cfg.sCfg.showLogo)
        std::cout << '\n' << unhumanArchiverLogo << '\n';

    std::cout << "Cfg:\n" << this->cfg.prettyPrint() << '\n';
}

BinanceDataSink::~BinanceDataSink() {
    stop();
}

template <auto service> bool BinanceDataSink::launch(pthread_t &thread) {
    if (!(this->*service))
        return true;
    pthread_t id{};
    const auto start = [](void *arg) -> void * {
        auto &sink = *static_cast<BinanceDataSink *>(arg);
        if (auto status = (sink.*service)->run(); !status) {
            sink.failure.fail(std::move(status.error()));
            sink.requestStop();
        }
        return nullptr;
    };
    if (pthread_create(&id, nullptr, start, this))
        return false;
    thread = id;
    return true;
}

void BinanceDataSink::run() {
    const std::lock_guard lock(lifecycle);
    if (started.exchange(true))
        failure.fail("BinanceDataSink can only be started once");
    if (!srbPool.ready())
        failure.fail("Unable to reserve ingress shared memory");
    if (failure.failed() || !pinThread(cfg.sCfg.downstreamCpu)) {
        failure.fail("Cannot pin sink");
        requestStop();
        return;
    }
    if (!launch<&BinanceDataSink::dataCollector>(collectorThread) || !launch<&BinanceDataSink::qFeeder>(feederThread) ||
        !launch<&BinanceDataSink::streamSrv>(streamThread) || !streamSrv->waitForNetwork() ||
        !launch<&BinanceDataSink::snapshotSrv>(snapshotThread) ||
        !launch<&BinanceDataSink::emergencySender>(emergencyThread)) {
        failure.fail("Cannot start sink worker");
        requestStop();
        if (!streamThread)
            for (auto &[key, ring] : srbPool.srbPool)
                ring.close();
    }
}

void BinanceDataSink::stop() {
    const std::lock_guard lock(lifecycle);
    if (!started)
        return;
    requestStop();
    const auto join = [](pthread_t &thread) {
        if (thread) {
            pthread_join(thread, nullptr);
            thread = {};
        }
    };
    join(streamThread);
    join(snapshotThread);
    join(feederThread);
    collectorStopFlag.store(true, std::memory_order_release);
    join(collectorThread);
    join(emergencyThread);
}

void BinanceDataSink::requestStop() noexcept {
    stopFlag.store(true, std::memory_order_release);
}

bool BinanceDataSink::isRunning() const {
    return started && !stopFlag.load(std::memory_order_acquire);
}

std::string BinanceDataSink::error() const {
    return failure.message();
}
