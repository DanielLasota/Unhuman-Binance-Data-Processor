#include "data_sink/DataSinkFacade.hpp"
#include "core/Logo.hpp"
#include "core/Network.hpp"

BinanceDataSink::BinanceDataSink(
    const DataSinkCfg &cfg,
    const std::function<void(std::string_view)> &observer
)
    : cfg(cfg),
      qfp(cfg) {
    this->cfg.validate();

    initializeNetwork();

    if (this->cfg.saveTarget == SaveTargetEnum::Backblaze)
        emergencySender = std::make_unique<EmergencySender>(this->cfg, uploaderStopFlag, this->cfg.runtimeCfg.retryIntervalSeconds);

    for (const auto m : cfg.instruments.getMarkets()) {
        for (const auto st : {StreamType::TradeStream, StreamType::DifferenceDepthStream})
            srbs[apSrbIdx(m, st)] = std::make_unique<SharedRingBuffer>(this->cfg.runtimeCfg.srbCapacityBytes, this->cfg.runtimeCfg.maxMessageBytes);
    }

    dataCollector = std::make_unique<DataCollector>(this->cfg, qfp, stopFlag, srbs, failure, observer);
    streamSrv = std::make_unique<StreamService>(this->cfg, qfp, stopFlag, srbs, failure);
    snapshotSrv = std::make_unique<SnapshotSrv>(this->cfg, stopFlag, observer);

    if (this->cfg.showLogo)
        logMessage("\n" + std::string(binanceArchiverLogo));
    logMessage("Cfg:\n" + this->cfg.prettyPrint());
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
        t2 = std::thread([this, guarded] {
            guarded([this] {
                dataCollector->run();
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
            for (auto &channel : srbs)
                if (channel)
                    channel->producerDone.store(true, std::memory_order_release);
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
    uploaderStopFlag.store(true, std::memory_order_release);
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

void BinanceDataSink::updateSubscriptions(
    const std::string &action,
    const Market market,
    const std::string &pair
) {
    streamSrv->updateSubscriptions(action, market, pair);
}

std::string BinanceDataSink::status() const {
    std::uint64_t received = 0;
    std::uint64_t bytes = 0;
    std::uint64_t overruns = 0;
    std::string laneStats = "[";
    for (std::size_t i = 0; i < srbs.size(); ++i)
        if (const auto &channel = srbs[i]) {
            received += dataCollector->received[i].load(std::memory_order_relaxed);
            bytes += dataCollector->receivedBytes[i].load(std::memory_order_relaxed);
            overruns += streamSrv->overruns[i].load(std::memory_order_relaxed);
            if (laneStats.size() > 1)
                laneStats += ',';
            laneStats += "{\"lane\":" + std::to_string(i) + ",\"received\":" + std::to_string(dataCollector->received[i].load(std::memory_order_relaxed)) + ",\"bytes\":" + std::to_string(dataCollector->receivedBytes[i].load(std::memory_order_relaxed)) + "}";
        }
    laneStats += ']';
    return "{\"received\":" + std::to_string(received) + ",\"bytes\":" + std::to_string(bytes) + ",\"accepted\":" + std::to_string(dataCollector->accepted.load()) + ",\"overruns\":" + std::to_string(overruns) + ",\"failed\":" + (failure.failed() ? "true" : "false") + ",\"lanes\":" + laneStats + "}";
}

std::unique_ptr<BinanceDataSink> launchDataSink(
    const DataSinkCfg &cfg
) {
    auto sink = std::make_unique<BinanceDataSink>(cfg);
    sink->run();
    return sink;
}
