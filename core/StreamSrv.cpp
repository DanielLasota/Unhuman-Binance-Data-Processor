#include "core/StreamSrv.hpp"
#include "utils/Runtime.hpp"
#include <fstream>
#include <algorithm>
#include <cctype>


StreamService::StreamService(
    const DataSinkCfg &cfg,
    QueueFlagsPool &queueFlagsPool,
    std::atomic<bool> &stopFlag,
    Channels &channels,
    FailureState &failure
)
    : cfg(cfg),
      queueFlagsPool(queueFlagsPool),
      stopFlag(stopFlag),
      channels(channels),
      failure(failure) {
}

void StreamService::run() {
    try {
        pinThread(cfg.runtime.downstreamCpu, cfg.runtime.pinThreads);
        for (const auto market : cfg.instruments.getMarkets()) {
            for (const auto streamType : {StreamType::DifferenceDepthStream, StreamType::TradeStream}) {
                AssetParams ap{market, streamType, cfg.instruments.getPairs(market), {}};
                tasks.emplace_back([this, ap] {
                    streamLoop(ap);
                });
            }
        }
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
    }
    for (auto &task : tasks)
        if (task.joinable())
            task.join();
    for (auto &channel : channels)
        if (channel)
            channel->producerDone.store(true, std::memory_order_release);
}

void StreamService::streamLoop(
    AssetParams ap
) {
    auto i = apChannelIdx(ap.market, ap.streamType);
    auto &srb = *channels[i];
    auto &qFlags = queueFlagsPool.getFlags(ap.market, ap.streamType);
    std::unique_ptr<Client> oldClient;
    std::unique_ptr<Client> newClient;
    std::unique_lock<std::mutex> overlap(overlapLock, std::defer_lock);
    std::uint32_t generation = 0;
    bool cid = false;
    auto control = [&](RecordKind kind, std::uint32_t value, bool id) {
        if (!srb.putControl(kind, value, id))
            throw BufferOverrun("Cannot publish ordered control record");
    };
    const auto source = std::string(toString(ap.market)) + " " + std::string(toString(ap.streamType));
    auto event = [&](std::string_view reason, LogLevel level = LogLevel::Warning) {
        logMessage(source + " Lane " + std::to_string(i) + ": " + std::string(reason), level, "_stream_srv");
        std::ofstream out(std::filesystem::path(cfg.savePath) / ("continuity_lane_" + std::to_string(i) + ".jsonl"), std::ios::app);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << "{\"rxEpochNs\":" << epochNs() << ",\"generation\":" << generation << ",\"event\":" << jsonQuote(reason) << "}\n";
    };
    try {
        pinThread(cfg.runtime.ingressCpus[i], cfg.runtime.pinThreads);
        auto nextRotation = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
        auto overlapDeadline = nextRotation;
        while (!stopFlag.load(std::memory_order_acquire)) {
            try {
                if (!newClient) {
                    std::vector<Subscription> changes;
                    {
                        const std::lock_guard lock(subscriptionMutex);
                        changes.swap(subscriptions[i]);
                    }
                    if (!changes.empty()) {
                        if (oldClient) {
                            oldClient->close();
                            oldClient.reset();
                        }
                        for (const auto &change : changes) {
                            auto it = std::ranges::find(ap.pairs, change.pair);
                            if (change.action == "subscribe" && it == ap.pairs.end())
                                ap.pairs.push_back(change.pair);
                            else if (change.action == "unsubscribe" && it != ap.pairs.end())
                                ap.pairs.erase(it);
                        }
                        if (ap.pairs.size() > 1024)
                            throw BufferOverrun("Subscription limit exceeded");
                        std::string payload = "[";
                        for (const auto &pair : ap.pairs) {
                            if (payload.size() > 1)
                                payload += ',';
                            payload += jsonQuote(pair);
                        }
                        payload += ']';
                        if (!srb.putControl(RecordKind::Subscription, generation, cid, payload))
                            throw BufferOverrun("Cannot publish subscription version");
                        event("subscription_change_reconnect_gap");
                    }
                    if (ap.pairs.empty()) {
                        sleepWithFlagCheck(stopFlag, std::chrono::milliseconds(20));
                        continue;
                    }
                }
                if (!oldClient) {
                    if (++generation == 0)
                        throw BufferOverrun("Connection generation exhausted");
                    control(RecordKind::Reconnect, generation, cid);
                    oldClient = std::make_unique<Client>(ap, cid, srb, generation, cfg.runtime);
                    oldClient->run();
                    nextRotation = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                }
                auto reconnectGeneration = qFlags.reconnectGeneration.load(std::memory_order_acquire);
                if ((oldClient && reconnectGeneration == oldClient->generation) || (newClient && reconnectGeneration == newClient->generation))
                    throw std::runtime_error("WebSocket server requested reconnect or rejected a request");
                if (newClient && qFlags.didWsSwitch.load(std::memory_order_acquire) == newClient->generation) {
                    oldClient->close();
                    oldClient = std::move(newClient);
                    cid = oldClient->cid;
                    qFlags.setSwitchingWsMode.store(0, std::memory_order_release);
                    isWsOverlapping.store(false, std::memory_order_release);
                    overlap.unlock();
                    nextRotation = std::chrono::steady_clock::now() + std::chrono::seconds(cfg.time.wsLifetimeSeconds);
                    event("rotation_committed", LogLevel::Info);
                    logMessage(source + " websockets switched successfully", LogLevel::Info, "_stream_srv");
                }
                bool progress = oldClient->poll();
                if (newClient)
                    progress = newClient->poll() || progress;
                auto now = std::chrono::steady_clock::now();
                if (newClient && now >= overlapDeadline)
                    throw BufferOverrun("Overlap deadline reached without Python state equality");
                if (!newClient && oldClient->isOpen() && now >= nextRotation && overlap.try_lock()) {
                    logMessage(source + " started changing ws", LogLevel::Info, "_stream_srv");
                    isWsOverlapping.store(true, std::memory_order_release);
                    if (++generation == 0)
                        throw BufferOverrun("Connection generation exhausted");
                    newClient = std::make_unique<Client>(ap, !oldClient->cid, srb, generation, cfg.runtime);
                    newClient->run();
                    control(RecordKind::BeginOverlap, generation, newClient->cid);
                    qFlags.setSwitchingWsMode.store(generation, std::memory_order_release);
                    overlapDeadline = now + std::chrono::seconds(cfg.runtime.overlapTimeoutSeconds);
                }
                if (!progress)
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
            } catch (const BufferOverrun &) {
                overruns[i].fetch_add(1, std::memory_order_relaxed);
                throw;
            } catch (const std::exception &error) {
                event(std::string("connection_gap: ") + error.what());
                if (newClient)
                    throw std::runtime_error("Connection failed during overlap; stopped without an unverified cutover");
                if (oldClient) {
                    try {
                        oldClient->close();
                    } catch (...) {
                    }
                    oldClient.reset();
                }
                sleepWithFlagCheck(stopFlag, std::chrono::seconds(cfg.runtime.retryDelaySeconds));
            }
        }
        for (auto *client : {oldClient.get(), newClient.get()})
            if (client) {
                try {
                    client->close();
                } catch (...) {
                }
            }
        srb.close();
    } catch (...) {
        failure.capture();
        stopFlag.store(true, std::memory_order_release);
        try {
            event("stream_failed_gap_or_uncommitted_backlog", LogLevel::Error);
            srb.close();
        } catch (...) {
        }
        srb.producerDone.store(true, std::memory_order_release);
    }
    if (overlap.owns_lock())
        isWsOverlapping.store(false, std::memory_order_release);
}

void StreamService::updateSubscriptions(
    const std::string &action,
    Market market,
    const std::string &pair
) {
    if (action != "subscribe" && action != "unsubscribe")
        throw std::invalid_argument("Unknown subscription action");
    if (pair.empty() || !std::ranges::all_of(pair, [](unsigned char ch) {
            return std::isalnum(ch) || ch == '_';
        }))
        throw std::invalid_argument("Invalid instrument name");
    auto normalized = pair;
    std::ranges::transform(normalized, normalized.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    const std::lock_guard lock(subscriptionMutex);
    for (auto streamType : {StreamType::TradeStream, StreamType::DifferenceDepthStream}) {
        auto i = apChannelIdx(market, streamType);
        if (!channels[i])
            throw std::invalid_argument("Market is not configured");
        if (subscriptions[i].size() >= 64)
            throw std::runtime_error("Subscription command queue is full");
    }
    for (auto streamType : {StreamType::TradeStream, StreamType::DifferenceDepthStream})
        subscriptions[apChannelIdx(market, streamType)].push_back({action, normalized});
}
