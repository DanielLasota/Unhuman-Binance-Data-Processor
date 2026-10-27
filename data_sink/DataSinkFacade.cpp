#include "data_sink/DataSinkFacade.hpp"
#include "core/Logo.hpp"
#include "core/Network.hpp"
#include "core/SpoolBudget.hpp"

BinanceDataSink::BinanceDataSink(
    const DataSinkCfg &cfg,
    std::function<void(std::string_view)> observer
)
    : cfg(cfg),
      qfp(cfg) {
    this->cfg.validate();
    if (this->cfg.saveTarget == SaveTargetEnum::Backblaze)
        this->cfg.runtime.spoolBudget = std::make_shared<SpoolBudget>(std::filesystem::path(this->cfg.savePath) / "spool", this->cfg.runtime.maxSpoolBytes);
    initializeNetwork();
    for (auto market : cfg.instruments.getMarkets()) {
        for (auto streamType : {StreamType::TradeStream, StreamType::DifferenceDepthStream})
            channels[apChannelIdx(market, streamType)] = std::make_unique<SharedRingBuffer>(this->cfg.runtime);
    }
    dataCollector = std::make_unique<DataCollector>(this->cfg, qfp, stopFlag, channels, failure, observer);
    streamSrv = std::make_unique<StreamService>(this->cfg, qfp, stopFlag, channels, failure);
    snapshotSrv = std::make_unique<SnapshotSrv>(this->cfg, stopFlag, observer);
    if (this->cfg.saveTarget == SaveTargetEnum::Backblaze)
        emergencySender = std::make_unique<EmergencySender>(this->cfg, uploaderStopFlag, this->cfg.runtime.retryIntervalSeconds);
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
    pinThread(cfg.runtime.downstreamCpu, cfg.runtime.pinThreads);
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
        p2 = std::thread([this, guarded] {
            guarded([this] {
                dataCollector->run();
            });
        });
        p1 = std::thread([this, guarded] {
            guarded([this] {
                streamSrv->run();
            });
        });
        p3 = std::thread([this, guarded] {
            guarded([this] {
                snapshotSrv->run();
            });
        });
        if (emergencySender)
            p4 = std::thread([this, guarded] {
                guarded([this] {
                    emergencySender->run();
                });
            });
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
        if (!p1.joinable())
            for (auto &channel : channels)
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
    if (p1.joinable())
        p1.join();
    if (p3.joinable())
        p3.join();
    if (p2.joinable())
        p2.join();
    uploaderStopFlag.store(true, std::memory_order_release);
    if (p4.joinable())
        p4.join();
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
    Market market,
    const std::string &pair
) {
    streamSrv->updateSubscriptions(action, market, pair);
}

std::string BinanceDataSink::status() const {
    std::uint64_t received = 0;
    std::uint64_t bytes = 0;
    std::uint64_t overruns = 0;
    std::size_t highWater = 0;
    std::string laneStats = "[";
    for (std::size_t i = 0; i < channels.size(); ++i)
        if (const auto &channel = channels[i]) {
            received += channel->received.load(std::memory_order_relaxed);
            bytes += channel->receivedBytes.load(std::memory_order_relaxed);
            overruns += channel->overruns.load(std::memory_order_relaxed);
            highWater += channel->highWaterSlabs.load(std::memory_order_relaxed);
            if (laneStats.size() > 1)
                laneStats += ',';
            laneStats += "{\"lane\":" + std::to_string(i) + ",\"received\":" + std::to_string(channel->received.load(std::memory_order_relaxed)) + ",\"bytes\":" + std::to_string(channel->receivedBytes.load(std::memory_order_relaxed)) + "}";
        }
    laneStats += ']';
    return "{\"received\":" + std::to_string(received) + ",\"bytes\":" + std::to_string(bytes) + ",\"accepted\":" + std::to_string(dataCollector->accepted.load()) + ",\"overruns\":" + std::to_string(overruns) + ",\"sumLaneHighWaterSlabs\":" + std::to_string(highWater) + ",\"failed\":" + (failure.failed() ? "true" : "false") + ",\"lanes\":" + laneStats + "}";
}

std::unique_ptr<BinanceDataSink> launchDataSink(
    const DataSinkCfg &cfg
) {
    auto sink = std::make_unique<BinanceDataSink>(cfg);
    sink->run();
    return sink;
}
