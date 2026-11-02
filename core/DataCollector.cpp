#include "core/DataCollector.hpp"
#include <algorithm>


DataCollector::DataCollector(
    const DataSinkCfg &cfg,
    QueuePoolDataSink &queuePool,
    std::atomic<bool> &stopFlag,
    SrbPool &srbPool,
    FailureState &failure
):
    cfg(cfg),
    stopFlag(stopFlag),
    srbPool(srbPool),
    failure(failure),
    queuePool(queuePool) {
}

//todo: split srb.get n queue.put_nowait

void DataCollector::process(Market market, StreamType streamType, const std::string &msg, std::uint64_t ts, bool cid) {
    const auto i = apSrbIdx(market, streamType);
    received[i].fetch_add(1, std::memory_order_relaxed);
    receivedBytes[i].fetch_add(msg.size(), std::memory_order_relaxed);
    const auto stream = streamName(msg);
    const auto separator = stream.find('@');

    if (separator == std::string::npos)
        throw std::runtime_error("Malformed combined stream name");

    const auto pair = stream.substr(0, separator);
    const auto &pairs = cfg.instruments.getPairs(market);

    if (std::ranges::find(pairs, pair) == pairs.end())
        throw std::runtime_error("Received an unsubscribed instrument");

    if (stream.substr(separator) != (streamType == StreamType::TradeStream ? "@trade" : "@depth@100ms"))
        throw std::runtime_error("Unexpected stream kind; raw trade feed is required");

    if (msg.find(pair) == std::string::npos)
        throw std::runtime_error("Escaped instrument names are not supported");

    ts = market == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
    auto filter = [&](auto *queue) {
        queue->put(msg, ts, cid);
        while (!queue->empty()) {
            auto output = queue->getNowait();
            {
                const std::lock_guard lock(archiveMutex);
                archive.push_back({market, streamType, pair, std::move(output), msg.size() + 32});
            }
            accepted.fetch_add(1, std::memory_order_relaxed);
            archiveReady.notify_one();
        }
    };
    std::visit(filter, *queuePool.getQueue(market, streamType));
}

void DataCollector::archiveLoop() {
    try {
        pinThread(cfg.runtimeCfg.downstreamCpu, cfg.runtimeCfg.pinThreads);
        ArchiveSegmentStore store(cfg);
        for (;;) {
            store.rotate();
            std::unique_lock lock(archiveMutex);
            archiveReady.wait_for(lock, std::chrono::milliseconds(100), [&] {
                return collectorDone || !archive.empty();
            });
            if (archive.empty()) {
                if (collectorDone)
                    break;
                continue;
            }
            auto msg = std::move(archive.front());
            archive.pop_front();
            lock.unlock();
            store.append(msg.m, msg.st, msg.pair, msg.msg, msg.bytes);
        }
        store.flush();
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }
    archiverDone.store(true, std::memory_order_release);
}

void DataCollector::run() {
    std::thread archThread;

    try {
        pinThread(cfg.runtimeCfg.downstreamCpu, cfg.runtimeCfg.pinThreads);
        std::string msg;
        std::uint64_t ts = 0;
        bool cid = false;

        archThread = std::thread([this] {
            archiveLoop();
        });

        for (;;) {
            bool allDone = true;
            for (const auto &[key, queue] : queuePool.queueLookup) {
                const auto [market, streamType] = key;
                if (cfg.instruments.getPairs(market).empty())
                    continue;
                auto &srb = srbPool.getSrb(market, streamType);
                if (srb.getNowait(msg, ts, cid))
                    process(market, streamType, msg, ts, cid);
                if (!srb.producerDone.load(std::memory_order_acquire) || !srb.empty())
                    allDone = false;
            }
            if (allDone)
                break;
            if (archiverDone.load(std::memory_order_acquire))
                failure.rethrow();
        }
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }
    {
        const std::lock_guard lock(archiveMutex);
        collectorDone = true;
    }
    archiveReady.notify_one();
    if (archThread.joinable())
        archThread.join();
}
