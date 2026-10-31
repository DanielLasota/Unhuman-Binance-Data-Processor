#include "core/DataCollector.hpp"
#include <simdjson.h>
#include <algorithm>

DataCollector::DataCollector(
    const DataSinkCfg &cfg,
    std::array<QueueFlags,6> &qf,
    std::atomic<bool> &stopFlag,
    Srbs &srbs,
    FailureState &failure,
    std::function<void(std::string_view)> observer
)
    : cfg(cfg),
      queueFlags(qf),
      stopFlag(stopFlag),
      srbs(srbs),
      failure(failure),
      observer(std::move(observer)) {
    for (auto m : cfg.instruments.getMarkets()) {
        for (const auto st : {StreamType::TradeStream, StreamType::DifferenceDepthStream}) {
            auto &lane = lanes[apSrbIdx(m, st)];
            lane.ap = AssetParams{m, st, cfg.instruments.getPairs(m), {}};
            auto pairsN = static_cast<int>(lane.ap.pairs.size());
            if (st == StreamType::TradeStream)
                lane.tq = std::make_unique<TradeQueue>(m, pairsN);
            else
                lane.ddq = std::make_unique<DifferenceDepthQueue>(m, pairsN);
        }
    }
}

void DataCollector::updateQueue(const std::size_t i) {
    auto &lane = lanes[i];
    auto &flags = queueFlags[i];

    auto update = [&](auto &queue) {
        if (flags.reset.load(std::memory_order_acquire) && srbs[i]->empty()) {
            queue.didWsSwitch = false;
            queue.setContinuousListeningMode();
            if constexpr (requires { queue.lastMsgSigns; })
                queue.lastMsgSigns.clear();
            lane.switchingWs = false;
            flags.reconnect.store(false, std::memory_order_release);
            flags.didWsSwitch.store(false, std::memory_order_release);
            flags.reset.store(false, std::memory_order_release);
        }
        if (flags.setSwitchingWsMode.load(std::memory_order_acquire) && srbs[i]->empty()) {
            queue.didWsSwitch = false;
            queue.setSwitchingWsMode();
            lane.switchingWs = true;
            flags.didWsSwitch.store(false, std::memory_order_release);
            flags.setSwitchingWsMode.store(false, std::memory_order_release);
        }
    };
    if (lane.tq)
        update(*lane.tq);
    else
        update(*lane.ddq);
}

void DataCollector::process(
    const std::size_t i,
    const std::string &msg,
    std::uint64_t ts,
    bool cid
) {
    auto &lane = lanes[i];
    auto &flags = queueFlags[i];
    thread_local simdjson::dom::parser parser;

    if (msg.find("\"stream\"") == std::string::npos) {
        if (!lane.switchingWs && cid != (lane.tq ? lane.tq->acceptedCid : lane.ddq->acceptedCid))
            return;
        bool reconnect = msg.find("serverShutdown") != std::string::npos;
        try {
            const auto document = parser.parse(msg).value();
            simdjson::dom::element code;
            reconnect = reconnect || !document["code"].get(code);
        } catch (const simdjson::simdjson_error &) {
            reconnect = true;
        }
        if (reconnect) {
            if (lane.switchingWs)
                throw std::runtime_error("WebSocket server error during overlap");
            flags.reconnect.store(true, std::memory_order_release);
        }
        return;
    }
    received[i].fetch_add(1, std::memory_order_relaxed);
    receivedBytes[i].fetch_add(msg.size(), std::memory_order_relaxed);
    const auto document = parser.parse(msg).value();
    std::string_view stream = document["stream"].get_string();

    const auto separator = stream.find('@');
    if (separator == std::string_view::npos)
        throw std::runtime_error("Malformed combined stream name");
    const auto pair = stream.substr(0, separator);
    if (std::ranges::find(lane.ap.pairs, pair) == lane.ap.pairs.end())
        throw std::runtime_error("Received an unsubscribed instrument");

    auto expected = lane.ap.streamType == StreamType::TradeStream ? "@trade" : "@depth@100ms";

    if (stream.substr(separator) != expected)
        throw std::runtime_error("Unexpected stream kind; raw trade feed is required");

    if (msg.find(pair) == std::string::npos)
        throw std::runtime_error("Escaped instrument names are not supported");

    const std::string ownedPair(pair);
    ts = lane.ap.market == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
    auto filter = [&](auto &queue) {
        queue.put(msg, ts, cid);
        while (!queue.empty()) {
            ArchiveMessage output{
                lane.ap.market,
                lane.ap.streamType,
                ownedPair,
                queue.getNowait(),
                msg.size() + 32};
            {
                const std::lock_guard lock(archiveMutex);
                archive.push_back(std::move(output));
            }
            accepted.fetch_add(1, std::memory_order_relaxed);
            archiveReady.notify_one();
        }
        if (queue.didWsSwitch && lane.switchingWs) {
            flags.didWsSwitch.store(true, std::memory_order_release);
            queue.didWsSwitch = false;
            lane.switchingWs = false;
        }
    };
    if (lane.tq)
        filter(*lane.tq);
    else
        filter(*lane.ddq);
}

void DataCollector::archiveLoop() {
    try {
        pinThread(cfg.runtimeCfg.downstreamCpu, cfg.runtimeCfg.pinThreads);
        ArchiveSegmentStore store(cfg);
        for (;;) {
            ArchiveMessage message;
            bool hasMessage = false;
            {
                std::unique_lock lock(archiveMutex);
                archiveReady.wait_for(lock, std::chrono::milliseconds(100), [&] {
                    return collectorDone || !archive.empty();
                });
                if (!archive.empty()) {
                    message = std::move(archive.front());
                    archive.pop_front();
                    hasMessage = true;
                } else if (collectorDone)
                    break;
            }
            if (hasMessage) {
                store.append(message.m, message.st, message.pair, message.msg, message.bytes);
                if (observer)
                    observer(message.msg);
            }
            store.rotate();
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
        msg.reserve(cfg.runtimeCfg.maxMessageBytes);
        archThread = std::thread([this] {
            archiveLoop();
        });
        for (;;) {
            bool allDone = true;
            for (std::size_t i = 0; i < lanes.size(); ++i) {
                if (!srbs[i])
                    continue;
                if (srbs[i]->getNowait(msg, ts, cid))
                    process(i, msg, ts, cid);
                else
                    updateQueue(i);
                if (!srbs[i]->producerDone.load(std::memory_order_acquire) || !srbs[i]->empty())
                    allDone = false;
            }
            if (allDone)
                break;
            if (archiverDone.load(std::memory_order_acquire)) {
                failure.rethrow();
                throw std::runtime_error("Archiver stopped before collector");
            }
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
