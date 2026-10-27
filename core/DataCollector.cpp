#include "core/DataCollector.hpp"
#include <simdjson.h>
#include <algorithm>
#include <bit>
#include <fstream>

DataCollector::DataCollector(
    const DataSinkCfg &cfg,
    QueueFlagsPool &queueFlagsPool,
    std::atomic<bool> &stopFlag,
    Channels &channels,
    FailureState &failure,
    std::function<void(std::string_view)> observer
)
    : cfg(cfg),
      queueFlagsPool(queueFlagsPool),
      stopFlag(stopFlag),
      channels(channels),
      failure(failure),
      observer(std::move(observer)) {
    for (auto market : cfg.instruments.getMarkets()) {
        for (auto streamType : {StreamType::TradeStream, StreamType::DifferenceDepthStream}) {
            auto i = apChannelIdx(market, streamType);
            auto &lane = lanes[i];
            lane.ap = AssetParams{market, streamType, cfg.instruments.getPairs(market), {}};
            auto pairsN = static_cast<int>(lane.ap.pairs.size());
            if (streamType == StreamType::TradeStream)
                lane.tq = std::make_unique<TradeQueue>(market, pairsN);
            else
                lane.ddq = std::make_unique<DifferenceDepthQueue>(market, pairsN);
            lane.archive = std::make_unique<SpscRingBuffer<BatchRef>>(std::bit_ceil(channels[i]->capacity() + 1));
            lane.completed = std::make_unique<SpscRingBuffer<std::uint32_t>>(std::bit_ceil(channels[i]->capacity() + 1));
        }
    }
}

void DataCollector::process(
    std::size_t i,
    BatchRef batch
) {
    auto &lane = lanes[i];
    auto &flags = queueFlagsPool.getFlags(lane.ap.market, lane.ap.streamType);
    auto control = [&](auto &queue) {
        if (batch.kind == RecordKind::BeginOverlap) {
            lane.overlapGeneration = batch.generation;
            queue.didWsSwitch = false;
            queue.setSwitchingWsMode();
        } else if (batch.kind == RecordKind::CancelOverlap) {
            if (lane.overlapGeneration == batch.generation)
                queue.setContinuousListeningMode();
            lane.overlapGeneration = 0;
        } else if (batch.kind == RecordKind::Reconnect) {
            queue.acceptedCid = batch.cid;
            queue.notAcceptedCid = !batch.cid;
            queue.didWsSwitch = false;
            queue.setContinuousListeningMode();
            lane.overlapGeneration = 0;
            lane.minimumGeneration = batch.generation;
            if constexpr (requires { queue.lastMsgSigns; })
                queue.lastMsgSigns.clear();
        }
    };
    if (batch.kind != RecordKind::Message) {
        if (batch.kind == RecordKind::Subscription) {
            simdjson::dom::parser parser;
            auto payload = channels[i]->view(channels[i]->getSlab(batch.slabId).messages[0]);
            auto document = parser.parse(payload.data(), payload.size()).value();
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
            channels[i]->reclaim(batch.slabId);
        }
        if (lane.tq)
            control(*lane.tq);
        else
            control(*lane.ddq);
        return;
    }
    thread_local simdjson::ondemand::parser parser;
    auto &slab = channels[i]->getSlab(batch.slabId);
    for (std::size_t j = 0; j < batch.count; ++j) {
        auto &msg = slab.messages[j];
        if (msg.connectionGeneration < lane.minimumGeneration)
            continue;
        auto payload = channels[i]->view(msg);
        auto document = parser.iterate(payload.data(), payload.size(), payload.size() + simdjson::SIMDJSON_PADDING).value();
        std::string_view stream = document["stream"].get_string();
        auto separator = stream.find('@');
        if (separator == std::string_view::npos)
            throw std::runtime_error("Malformed combined stream name");
        auto pair = stream.substr(0, separator);
        auto it = std::ranges::find(lane.ap.pairs, pair);
        if (it == lane.ap.pairs.end())
            throw std::runtime_error("Received an unsubscribed instrument");
        auto expected = lane.ap.streamType == StreamType::TradeStream ? "@trade" : "@depth@100ms";
        if (stream.substr(separator) != expected)
            throw std::runtime_error("Unexpected stream kind; raw trade feed is required");
        msg.instrumentId = static_cast<std::uint32_t>(it - lane.ap.pairs.begin());
        auto rawPair = payload.find(pair);
        if (rawPair == std::string_view::npos)
            throw std::runtime_error("Escaped instrument names are not supported");
        slab.pairs[j] = payload.substr(rawPair, pair.size());
        auto ts = lane.ap.market == Market::Spot ? roundEpochNsToUs(msg.rxEpochNs) : roundEpochNsToMs(msg.rxEpochNs);
        auto filter = [&](auto &queue) {
            queue.put(payload, ts, msg.cid);
            if (!queue.empty()) {
                batch.accepted |= std::uint64_t{1} << j;
                queue.queue.pop_front();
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
    accepted.fetch_add(static_cast<std::uint64_t>(std::popcount(batch.accepted)), std::memory_order_relaxed);
    if (batch.accepted == 0)
        channels[i]->reclaim(batch.slabId);
    else if (!lane.archive->putNowait(batch))
        throw std::logic_error("Archive descriptor capacity invariant failed");
}

void DataCollector::archiveLoop() {
    try {
        pinThread(cfg.runtime.downstreamCpu, cfg.runtime.pinThreads);
        ArchiveSegmentStore store(cfg);
        for (;;) {
            bool progress = false;
            for (std::size_t i = 0; i < lanes.size(); ++i) {
                auto &lane = lanes[i];
                if (!lane.archive)
                    continue;
                BatchRef batch;
                if (!lane.archive->getNowait(batch))
                    continue;
                progress = true;
                auto &slab = channels[i]->getSlab(batch.slabId);
                for (std::size_t j = 0; j < batch.count; ++j) {
                    if (!(batch.accepted & (std::uint64_t{1} << j)))
                        continue;
                    auto &msg = slab.messages[j];
                    auto payload = channels[i]->view(msg);
                    store.append(lane.ap.market, lane.ap.streamType, slab.pairs[j], msg, payload);
                    if (observer)
                        observer(withReceiveTimestamp(payload, lane.ap.market == Market::Spot ? roundEpochNsToUs(msg.rxEpochNs) : roundEpochNsToMs(msg.rxEpochNs)));
                }
                if (!lane.completed->putNowait(batch.slabId))
                    throw std::logic_error("Completion capacity invariant failed");
            }
            store.rotate();
            if (!progress) {
                if (collectorDone.load(std::memory_order_acquire)) {
                    bool empty = true;
                    for (const auto &lane : lanes)
                        if (lane.archive && !lane.archive->empty())
                            empty = false;
                    if (empty)
                        break;
                }
                std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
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
        pinThread(cfg.runtime.downstreamCpu, cfg.runtime.pinThreads);
        archThread = std::thread([this] {
            archiveLoop();
        });
        for (;;) {
            bool progress = false;
            bool allDone = true;
            for (std::size_t i = 0; i < lanes.size(); ++i) {
                if (!channels[i])
                    continue;
                std::uint32_t slabId;
                while (lanes[i].completed->getNowait(slabId))
                    channels[i]->reclaim(slabId);
                std::size_t bytes = 0;
                for (int budget = 0; budget < 4 && bytes < cfg.runtime.drainBytes; ++budget) {
                    BatchRef batch;
                    if (!channels[i]->getNowait(batch))
                        break;
                    progress = true;
                    if (batch.kind == RecordKind::Message) {
                        auto &slab = channels[i]->getSlab(batch.slabId);
                        for (std::size_t j = 0; j < batch.count; ++j)
                            bytes += slab.messages[j].length;
                    }
                    process(i, batch);
                }
                if (!channels[i]->producerDone.load(std::memory_order_acquire) || !channels[i]->empty())
                    allDone = false;
            }
            if (allDone)
                break;
            if (archiverDone.load(std::memory_order_acquire)) {
                failure.rethrow();
                throw std::runtime_error("Archiver stopped before collector");
            }
            if (!progress)
                std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }
    collectorDone.store(true, std::memory_order_release);
    while (archThread.joinable() && !archiverDone.load(std::memory_order_acquire)) {
        for (std::size_t i = 0; i < lanes.size(); ++i) {
            if (!channels[i])
                continue;
            std::uint32_t slabId;
            while (lanes[i].completed->getNowait(slabId))
                channels[i]->reclaim(slabId);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (archThread.joinable())
        archThread.join();
    for (std::size_t i = 0; i < lanes.size(); ++i) {
        if (!channels[i])
            continue;
        std::uint32_t slabId;
        while (lanes[i].completed->getNowait(slabId))
            channels[i]->reclaim(slabId);
    }
}
