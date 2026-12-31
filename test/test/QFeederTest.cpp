#include "core/QFeeder.hpp"
#include "core/QPool.hpp"
#include "core/SrbPool.hpp"
#include "utils/Runtime.hpp"
#include <array>
#include <cassert>
#include <iostream>
#include <thread>
#include <random>
#include <regex>
#ifdef _WIN32
#include <windows.h>
#else
#include <sched.h>
#endif


DataSinkCfg makeCfg() {
    DataSinkCfg cfg;
    cfg.instruments.spot.pairs = {"btcusdt", "ethusdt"};
    cfg.sCfg.connTimeOutS = 15;
    cfg.sCfg.uploadRetryIntervalS = 5;
    cfg.sCfg.emergencyRetryIntervalS = 3600;
#ifdef _WIN32
    cfg.sCfg.downstreamCpu = static_cast<int>(GetCurrentProcessorNumber());
#else
    cfg.sCfg.downstreamCpu = sched_getcpu();
#endif
    cfg.sCfg.cliCpus.fill(cfg.sCfg.downstreamCpu);
    return cfg;
}

std::string tradeMessage(std::size_t i) {
    return "{\"stream\":\"btcusdt@trade\",\"data\":{\"s\":\"BTCUSDT\",\"t\":" + std::to_string(i) + "}}";
}

std::string depthMessage(std::size_t i, bool cid) {
    return "{\"stream\":\"" + std::string(i % 2 ? "ethusdt" : "btcusdt") +
        "@depth@100ms\",\"data\":{\"E\":" + std::to_string(cid ? 23 : 17) + ",\"u\":" + std::to_string(i) + "}}";
}

void checkAlternating(int order) {
    auto cfg = makeCfg();
    cfg.instruments.usdMFutures.pairs = cfg.instruments.spot.pairs;
    QPool qPool(cfg);
    SrbPool srbPool(cfg);
    assert(srbPool.srbPool.size() == 8);
    constexpr std::size_t count = 130;
    for (auto &[key, queue] : qPool.qLookup) {
        std::visit(
            [](auto &q) {
                q.setSwitchingWsMode();
            },
            queue
        );
        for (bool cid : {false, true}) {
            auto &srb = srbPool.getSrb(key.first, key.second, cid);
            for (std::size_t i = 0; i < count; ++i) {
                const auto offset = order == 0 ? static_cast<unsigned>(cid)
                    : order == 1               ? 0U
                                               : static_cast<unsigned>(!cid);
                const auto ts = order == 1 ? 1000000 : 1000000 + i * 2000 + offset;
                const auto msg = key.second == StreamType::TradeStream ? tradeMessage(i) : depthMessage(i, cid);
                assert(srb.putNowait(msg, ts));
            }
            srb.close();
        }
    }
    std::atomic<bool> stop{};
    QFeeder qFeeder(qPool, srbPool, cfg.sCfg.downstreamCpu, stop);
    assert(qFeeder.run());
    for (auto &[key, queue] : qPool.qLookup) {
        std::visit(
            [&](auto &q) {
                assert(q.didWsSwitch.load() && q.acceptedCid && q.qsize() == count);
                const std::size_t switchAt = key.second == StreamType::TradeStream ? 1 : 2;
                for (std::size_t i = 0; i < count; ++i) {
                    const bool cid = i >= switchAt;
                    const auto msg = key.second == StreamType::TradeStream ? tradeMessage(i) : depthMessage(i, cid);
                    const auto offset = order == 0 ? static_cast<unsigned>(cid)
                        : order == 1               ? 0U
                                                   : static_cast<unsigned>(!cid);
                    const auto ts = order == 1 ? 1000000 : 1000000 + i * 2000 + offset;
                    const auto roundedTs = key.first == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
                    assert(q.getNowait() == withReceiveTimestamp(msg, roundedTs));
                }
                assert(q.empty());
            },
            queue
        );
    }
    for (auto &[key, srb] : srbPool.srbPool)
        assert(srb.empty());
}

void checkSingleRing(bool cid) {
    auto cfg = makeCfg();
    cfg.instruments.spot.streamTypes = {StreamType::TradeStream};
    QPool qPool(cfg);
    SrbPool srbPool(cfg);
    auto &q = std::get<TradeQueue>(*qPool.getQueue(Market::Spot, StreamType::TradeStream));
    q.acceptedCid = cid;
    q.notAcceptedCid = !cid;
    auto &srb = srbPool.getSrb(Market::Spot, StreamType::TradeStream, cid);
    constexpr std::size_t count = 130;
    for (std::size_t i = 0; i < count; ++i)
        assert(srb.putNowait(tradeMessage(i), (count - i) * 1000));
    for (auto &[key, ring] : srbPool.srbPool)
        ring.close();
    std::atomic<bool> stop{};
    QFeeder qFeeder(qPool, srbPool, cfg.sCfg.downstreamCpu, stop);
    assert(qFeeder.run());
    assert(q.qsize() == count);
    for (std::size_t i = 0; i < count; ++i)
        assert(q.getNowait() == withReceiveTimestamp(tradeMessage(i), count - i));
    assert(q.empty());
}

void checkTimestampIndependentAlternation(std::uint64_t differenceNs, bool earlierCid) {
    auto cfg = makeCfg();
    cfg.instruments.spot.streamTypes = {StreamType::TradeStream};
    QPool qPool(cfg);
    SrbPool srbPool(cfg);
    auto &q = std::get<TradeQueue>(*qPool.getQueue(Market::Spot, StreamType::TradeStream));
    q.setSwitchingWsMode();
    const std::uint64_t tsA = 1'000'000'000 + (earlierCid ? differenceNs : 0);
    const std::uint64_t tsB = 1'000'000'000 + (earlierCid ? 0 : differenceNs);
    for (bool cid : {false, true}) {
        auto &srb = srbPool.getSrb(Market::Spot, StreamType::TradeStream, cid);
        assert(srb.putNowait(tradeMessage(0), cid ? tsB : tsA));
        assert(srb.putNowait(tradeMessage(1), cid ? tsB : tsA));
        srb.close();
    }
    std::atomic<bool> stop{};
    QFeeder qFeeder(qPool, srbPool, cfg.sCfg.downstreamCpu, stop);
    assert(qFeeder.run());
    assert(q.didWsSwitch.load() && q.acceptedCid && q.qsize() == 2);
    assert(q.getNowait() == withReceiveTimestamp(tradeMessage(0), roundEpochNsToUs(tsA)));
    assert(q.getNowait() == withReceiveTimestamp(tradeMessage(1), roundEpochNsToUs(tsB)));
    assert(q.empty());
}

void checkBacklogWithoutAlignment(bool oldCid) {
    auto cfg = makeCfg();
    QPool qPool(cfg);
    SrbPool srbPool(cfg);
    constexpr std::size_t count = 134;
    for (auto &[key, queue] : qPool.qLookup) {
        std::visit(
            [oldCid](auto &q) {
                q.acceptedCid = oldCid;
                q.notAcceptedCid = !oldCid;
                q.setSwitchingWsMode();
            },
            queue
        );
        for (bool cid : {false, true}) {
            auto &srb = srbPool.getSrb(key.first, key.second, cid);
            for (std::size_t i = cid == oldCid ? 0 : 2; i < count; ++i) {
                const auto msg = key.second == StreamType::TradeStream ? tradeMessage(i) : depthMessage(i, cid);
                assert(srb.putNowait(msg, 1'000'000'000 + i * 100'000'000));
            }
            srb.close();
        }
    }
    std::atomic<bool> stop{};
    QFeeder qFeeder(qPool, srbPool, cfg.sCfg.downstreamCpu, stop);
    assert(qFeeder.run());
    for (auto &[key, queue] : qPool.qLookup) {
        std::visit(
            [&](auto &q) {
                const bool shouldSwitch = key.second == StreamType::DifferenceDepthStream;
                assert(q.didWsSwitch.load() == shouldSwitch);
                assert(q.acceptedCid == (shouldSwitch ? !oldCid : oldCid) && q.qsize() == count);
                for (std::size_t i = 0; i < count; ++i) {
                    const auto msg = key.second == StreamType::TradeStream ? tradeMessage(i) : depthMessage(i, oldCid);
                    assert(q.getNowait() == withReceiveTimestamp(msg, 1'000'000 + i * 100'000));
                }
                assert(q.empty());
            },
            queue
        );
    }
    for (auto &[key, srb] : srbPool.srbPool)
        assert(srb.empty());
}

void checkConcurrentDrain(bool acceptedCid) {
    auto cfg = makeCfg();
    cfg.instruments.spot.streamTypes = {StreamType::TradeStream};
    QPool qPool(cfg);
    SrbPool srbPool(cfg);
    auto &q = std::get<TradeQueue>(*qPool.getQueue(Market::Spot, StreamType::TradeStream));
    q.acceptedCid = acceptedCid;
    q.notAcceptedCid = !acceptedCid;
    std::atomic<bool> stop{};
    QFeeder qFeeder(qPool, srbPool, cfg.sCfg.downstreamCpu, stop);
    std::thread consumer([&] {
        assert(qFeeder.run());
    });
    std::array<std::thread, 2> producers;
    constexpr std::size_t count = 20000;
    for (std::size_t cid = 0; cid < producers.size(); ++cid) {
        producers[cid] = std::thread([&, cid] {
            auto &srb = srbPool.getSrb(Market::Spot, StreamType::TradeStream, cid != 0);
            for (std::size_t i = 0; i < count; ++i) {
                const auto msg = tradeMessage(i);
                while (!srb.putNowait(msg, i * 1000))
                    std::this_thread::yield();
            }
        });
    }
    for (auto &producer : producers)
        producer.join();
    for (auto &[key, srb] : srbPool.srbPool)
        srb.close();
    consumer.join();
    assert(q.qsize() == count);
    for (std::size_t i = 0; i < count; ++i)
        assert(q.getNowait() == withReceiveTimestamp(tradeMessage(i), i));
    for (auto &[key, srb] : srbPool.srbPool)
        assert(srb.empty());
}

class QFeederTest {
    public:
        static void pressure(bool release, bool interrupt = false) {
            using namespace std::chrono_literals;
            auto cfg = makeCfg();
            cfg.instruments.spot.streamTypes = {StreamType::TradeStream};
            QPool queues(cfg);
            SrbPool rings(cfg);
            auto &queue = std::get<TradeQueue>(*queues.getQueue(Market::Spot, StreamType::TradeStream));
            std::atomic<bool> stop{};
            QFeeder feeder(queues, rings, cfg.sCfg.downstreamCpu, stop);
            assert(feeder.budget > 0);
            const auto bytes = QMsg::charge(tradeMessage(1).size());
            feeder.budget = 2 * bytes;
            for (auto &[key, ring] : rings.srbPool)
                for (int i = 1; i <= 3; ++i)
                    assert(ring.putNowait(tradeMessage(i), i * 1000));

            WorkerResult status;
            std::jthread thread([&] {
                status = feeder.run();
            });
            const auto until = std::chrono::steady_clock::now() + 8s;
            while (queue.qsize() < 2) {
                assert(std::chrono::steady_clock::now() < until);
                std::this_thread::yield();
            }
            std::this_thread::sleep_for(20ms);
            assert(!stop.load() && queue.qsize() == 2);
            assert(!rings.getSrb(Market::Spot, StreamType::TradeStream, false).empty());
            std::size_t consumed{};
            if (release) {
                for (int i = 1; i <= 2; ++i)
                    assert(queue.getNowait(&consumed) == withReceiveTimestamp(tradeMessage(i), i));
                assert(consumed == feeder.budget);
                assert(queue.empty());
                queues.released.fetch_add(consumed, std::memory_order_release);
            } else {
                if (interrupt)
                    stop.store(true, std::memory_order_release);
                while (!stop.load(std::memory_order_acquire)) {
                    assert(std::chrono::steady_clock::now() < until);
                    std::this_thread::sleep_for(2ms);
                }
                auto &input = rings.getSrb(Market::Spot, StreamType::TradeStream, false);
                assert(input.putNowait(tradeMessage(4), 4000));
                assert(input.putNowait(tradeMessage(5), 5000));
                while (queue.qsize() < 4) {
                    assert(std::chrono::steady_clock::now() < until);
                    std::this_thread::yield();
                }
                std::this_thread::sleep_for(20ms);
                assert(queue.qsize() == 4 && !input.empty());
            }
            for (auto &[key, ring] : rings.srbPool)
                ring.close();
            thread.join();
            assert(status.has_value() == (release || interrupt));
            if (!status)
                assert(status.error().starts_with("Collector backlog exhausted"));
            assert(stop.load() != release);
            const int expected = release ? 3 : 5;
            for (int i = release ? 3 : 1; i <= expected; ++i)
                assert(queue.getNowait(&consumed) == withReceiveTimestamp(tradeMessage(i), i));
            assert(queue.empty() && consumed == expected * bytes);
            for (auto &[key, ring] : rings.srbPool)
                assert(ring.empty());
        }

        static void invalidDuringSwitch() {
            auto cfg = makeCfg();
            cfg.instruments.spot.streamTypes = {StreamType::TradeStream};
            QPool queues(cfg);
            SrbPool rings(cfg);
            auto &queue = std::get<TradeQueue>(*queues.getQueue(Market::Spot, StreamType::TradeStream));
            queue.setSwitchingWsMode();
            auto &input = rings.getSrb(Market::Spot, StreamType::TradeStream, false);
            assert(input.putNowait("{}", 3000));
            assert(input.putNowait(tradeMessage(5), 5000));
            for (auto &[key, ring] : rings.srbPool)
                ring.close();
            std::atomic<bool> stop{};
            QFeeder feeder(queues, rings, cfg.sCfg.downstreamCpu, stop);
            auto status = feeder.run();
            assert(!status && status.error().starts_with("Invalid raw trade") && stop);
            assert(!queue.didWsSwitch && queue.qsize() == 1);
            assert(queue.getNowait() == withReceiveTimestamp(tradeMessage(5), 5));
        }
};

void checkSignatures() {
    const std::regex trade(R"pattern("s":"([^"]+)","t":(\d+))pattern");
    const std::regex depth(R"("E":\d+,)");
    constexpr std::array<std::string_view, 14> parts{
        R"("s":")",
        R"(","t":)",
        "A",
        "7",
        "9000",
        R"("E":)",
        ",",
        R"("s":"A","t":1)",
        R"("E":88,)",
        R"("E":,)",
        R"("s":"","t":)",
        "\n",
        "_",
        R"("t":)"
    };
    std::mt19937 random(55);
    for (int i = 0; i < 10000; ++i) {
        std::string text;
        const auto size = random() % 18;
        for (unsigned j = 0; j < size; ++j)
            text += parts[random() % parts.size()];
        std::smatch match;
        const auto signature = std::regex_search(text, match, trade) ? match.str() : "";
        assert(TradeQueue::SwitchingWsStrategy::getMsgSigns(text) == signature);
        assert(DepthQueue::SwitchingWsStrategy::delEventTs(text) == std::regex_replace(text, depth, ""));
    }
    const std::string digits(SRB::capacity - 100, '8');
    const auto signature = R"("s":"A","t":)" + digits;
    assert(TradeQueue::SwitchingWsStrategy::getMsgSigns(signature) == signature);
    assert(TradeQueue::SwitchingWsStrategy::getMsgSigns(R"("s":")" + digits).empty());
    assert(DepthQueue::SwitchingWsStrategy::delEventTs(R"("E":)" + digits + ",tail") == "tail");
}

void checkDepthWindows() {
    using Window = std::deque<std::string>;
    std::mt19937 random(55);
    for (int width : {0, 1, 2, 18, 19, 64}) {
        for (int i = 0; i < 256; ++i) {
            std::map<bool, Window> windows;
            auto &a = windows[false];
            auto &b = windows[true];
            for (int j = 0; j < width; ++j)
                a.push_back(R"({"stream":"asset)" + std::to_string(j) + R"(@depth@100ms","data":{}})");
            if (width > 1 && i % 4 == 1)
                a.back() = a.front();
            b = a;
            if (width && i % 4 == 2)
                b[random() % width].push_back(' ');
            if (width && i % 4 == 3)
                std::swap(b.front(), b.back());
            if (width && i % 7 == 1)
                a.pop_front();
            if (i % 11 == 2)
                b.push_back("{}");
            const auto unique = [&](const Window &entries) {
                std::set<std::string> names;
                for (const auto &entry : entries)
                    names.insert(streamName(entry));
                return names.size() == static_cast<unsigned>(width);
            };
            const bool expected =
                a.size() == static_cast<unsigned>(width) && b.size() == a.size() && unique(a) && unique(b) && a == b;
            assert(DepthQueue::SwitchingWsStrategy::doLastTwoThrowsMatch(width, windows) == expected);
        }
    }
}

int main() {
    QFeederTest::pressure(true);
    QFeederTest::pressure(false);
    QFeederTest::pressure(false, true);
    QFeederTest::invalidDuringSwitch();
    checkSignatures();
    checkDepthWindows();
    for (int order = 0; order < 3; ++order)
        checkAlternating(order);
    checkSingleRing(false);
    checkSingleRing(true);
    for (bool earlierCid : {false, true})
        for (std::uint64_t differenceNs : {0ULL, 49'999'999ULL, 50'000'000ULL, 50'000'001ULL, 500'000'000ULL})
            checkTimestampIndependentAlternation(differenceNs, earlierCid);
    checkBacklogWithoutAlignment(false);
    checkBacklogWithoutAlignment(true);
    checkConcurrentDrain(false);
    checkConcurrentDrain(true);
    std::cout
        << "Dual-ring CID, timestamp-independent alternation, FIFO, backlog, cutover and shutdown checks passed\n";
}
