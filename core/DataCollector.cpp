#include "core/DataCollector.hpp"
#include <simdjson.h>
#include <algorithm>

DataCollector::DataCollector(
    const DataSinkCfg &cfg,
    QueueFlagsPool &queueFlagsPool,
    std::atomic<bool> &stopFlag,
    Srbs &srbs,
    FailureState &failure,
    std::function<void(std::string_view)> observer
)
    : cfg(cfg),
      queueFlagsPool(queueFlagsPool),
      stopFlag(stopFlag),
      channels(srbs),
      failure(failure),
      observer(std::move(observer)) {
    for (auto market : cfg.instruments.getMarkets()) {
        for (const auto streamType : {StreamType::TradeStream, StreamType::DifferenceDepthStream}) {
            auto &lane = lanes[apSrbIdx(market, streamType)];
            lane.ap = AssetParams{market, streamType, cfg.instruments.getPairs(market), {}};
            auto pairsN = static_cast<int>(lane.ap.pairs.size());
            if (streamType == StreamType::TradeStream)
                lane.tq = std::make_unique<TradeQueue>(market, pairsN);
            else
                lane.ddq = std::make_unique<DifferenceDepthQueue>(market, pairsN);
        }
    }
}

void DataCollector::process(
    std::size_t i,
    const Message &message
) {
    auto &lane = lanes[i];
    auto &flags = queueFlagsPool.getFlags(lane.ap.market, lane.ap.streamType);
    const auto &header = message.header;
    auto control = [&](auto &queue) {
        if (header.kind == RecordKind::BeginOverlap) {
            lane.overlapGeneration = header.generation;
            queue.didWsSwitch = false;
            queue.setSwitchingWsMode();
        } else if (header.kind == RecordKind::CancelOverlap) {
            if (lane.overlapGeneration == header.generation)
                queue.setContinuousListeningMode();
            lane.overlapGeneration = 0;
        } else if (header.kind == RecordKind::Reconnect) {
            queue.acceptedCid = header.cid;
            queue.notAcceptedCid = !header.cid;
            queue.didWsSwitch = false;
            queue.setContinuousListeningMode();
            lane.overlapGeneration = 0;
            lane.minimumGeneration = header.generation;
            if constexpr (requires { queue.lastMsgSigns; })
                queue.lastMsgSigns.clear();
        }
    };
    thread_local simdjson::dom::parser parser;
    if (header.kind != RecordKind::Message) {
        if (header.kind == RecordKind::Subscription) {
            auto document = parser.parse(message.msg).value();
            lane.ap.pairs.clear();
            for (auto pair : document.get_array())
                lane.ap.pairs.emplace_back(std::string_view(pair.get_string()));
            auto reset = [&](auto &queue) {
                queue.pairsAmount = static_cast<int>(lane.ap.pairs.size());
                queue.setContinuousListeningMode();
            };
            if (lane.tq)
                reset(*lane.tq);
            else
                reset(*lane.ddq);
        }
        if (lane.tq)
            control(*lane.tq);
        else
            control(*lane.ddq);
        return;
    }
    if (message.msg.find("\"stream\"") == std::string::npos) {
        if (header.generation < lane.minimumGeneration)
            return;
        bool reconnect = message.msg.find("serverShutdown") != std::string::npos;
        try {
            auto document = parser.parse(message.msg).value();
            simdjson::dom::element code;
            reconnect = reconnect || !document["code"].get(code);
        } catch (const simdjson::simdjson_error &) {
            reconnect = true;
        }
        if (reconnect) {
            if (lane.overlapGeneration)
                throw std::runtime_error("WebSocket server error during overlap");
            flags.reconnectGeneration.store(header.generation, std::memory_order_release);
        }
        return;
    }
    received[i].fetch_add(1, std::memory_order_relaxed);
    receivedBytes[i].fetch_add(message.msg.size(), std::memory_order_relaxed);
    if (header.generation < lane.minimumGeneration)
        return;
    const auto document = parser.parse(message.msg).value();
    std::string_view stream = document["stream"].get_string();
    auto separator = stream.find('@');
    if (separator == std::string_view::npos)
        throw std::runtime_error("Malformed combined stream name");
    auto pair = stream.substr(0, separator);
    if (std::ranges::find(lane.ap.pairs, pair) == lane.ap.pairs.end())
        throw std::runtime_error("Received an unsubscribed instrument");
    auto expected = lane.ap.streamType == StreamType::TradeStream ? "@trade" : "@depth@100ms";
    if (stream.substr(separator) != expected)
        throw std::runtime_error("Unexpected stream kind; raw trade feed is required");
    if (message.msg.find(pair) == std::string::npos)
        throw std::runtime_error("Escaped instrument names are not supported");
    const std::string ownedPair(pair);
    auto ts = lane.ap.market == Market::Spot ? roundEpochNsToUs(header.rxEpochNs) : roundEpochNsToMs(header.rxEpochNs);
    auto filter = [&](auto &queue) {
        queue.put(message.msg, ts, header.cid);
        while (!queue.empty()) {
            ArchiveMessage output{lane.ap.market, lane.ap.streamType, ownedPair, queue.getNowait(), message.msg.size() + 32};
            {
                const std::lock_guard lock(archiveMutex);
                archive.push_back(std::move(output));
            }
            accepted.fetch_add(1, std::memory_order_relaxed);
            archiveReady.notify_one();
        }
        if (queue.didWsSwitch && lane.overlapGeneration) {
            flags.didWsSwitch.store(lane.overlapGeneration, std::memory_order_release);
            queue.didWsSwitch = false;
            lane.overlapGeneration = 0;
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
                store.append(message.market, message.streamType, message.pair, message.msg, message.bytes);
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
        Message message;
        message.msg.reserve(cfg.runtimeCfg.maxMessageBytes);
        archThread = std::thread([this] {
            archiveLoop();
        });
        for (;;) {
            bool allDone = true;
            for (std::size_t i = 0; i < lanes.size(); ++i) {
                if (!channels[i])
                    continue;
                if (channels[i]->getNowait(message))
                    process(i, message);
                if (!channels[i]->producerDone.load(std::memory_order_acquire) || !channels[i]->empty())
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
