#include "core/QFeeder.hpp"
#include "core/QPool.hpp"
#include "core/SrbPool.hpp"
#include "utils/Runtime.hpp"
#include <filesystem>
#include <fstream>
#include <limits>
#include <thread>


namespace {
std::size_t queueBudget() {
    std::ifstream memory("/proc/meminfo");
    std::string key, unit;
    std::size_t value{}, available{};
    while (memory >> key >> value >> unit)
        if (key == "MemAvailable:") {
            available = value * 1024;
            break;
        }
    std::string path;
    if (std::getline(std::ifstream("/proc/self/cgroup"), path) && path.starts_with("0::/")) {
        auto group = std::filesystem::path(path.substr(3)).lexically_normal();
        while (group != group.root_path()) {
            const auto dir = "/sys/fs/cgroup" / group.relative_path();
            std::size_t max{}, current{};
            if (std::ifstream(dir / "memory.max") >> max && std::ifstream(dir / "memory.current") >> current)
                available = std::min(available, max - std::min(max, current));
            group = group.parent_path();
        }
    }
    return available / 8;
}
}

QFeeder::QFeeder(QPool &qPool, SrbPool &srbPool, int cpu, std::atomic<bool> &stopFlag):
    qPool(qPool),
    srbPool(srbPool),
    cpu(cpu),
    stopFlag(stopFlag),
    budget(queueBudget()) {
}

bool QFeeder::waitForSpace(std::size_t admitted, std::size_t &limit) {
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + 4s;
    while (!stopFlag.load(std::memory_order_acquire)) {
        limit = budget + qPool.released.load(std::memory_order_acquire);
        if (admitted < limit)
            return true;
        if (Clock::now() >= deadline)
            break;
        std::this_thread::sleep_for(1ms);
    }
    const bool exhausted = !stopFlag.exchange(true, std::memory_order_acq_rel);
    if (!draining) {
        draining = true;
        limit = admitted + std::min(budget, 4 * SRB::capacity * srbPool.srbPool.size());
        return !exhausted;
    }
    for (auto &[key, srb] : srbPool.srbPool)
        while (!srb.producerDone.load(std::memory_order_acquire))
            std::this_thread::sleep_for(1ms);
    limit = std::numeric_limits<std::size_t>::max();
    return !exhausted;
}

WorkerResult QFeeder::run() {
    if (!pinThread(cpu))
        return std::unexpected("Cannot pin QFeeder");
    if (!budget)
        return std::unexpected("No memory available for the collector backlog");
    std::string msg;
    std::uint64_t ts;
    std::size_t admitted = 0, limit = budget;
    bool allDone, exhausted = false, invalid = false;

    do {
        allDone = true;
        for (auto &[key, queue] : qPool.qLookup) {
            std::visit(
                [&](auto &q) {
                    auto &srb0 = srbPool.getSrb(key.first, key.second, false);
                    auto &srb1 = srbPool.getSrb(key.first, key.second, true);
                    const auto transfer = [&](SRB &srb, bool cid) {
                        if (!srb.getNowait(msg, ts))
                            return;
                        const auto stamp = key.first == Market::Spot ? roundEpochNsToUs(ts) : roundEpochNsToMs(ts);
                        switch (q.put(msg, stamp, cid)) {
                            case Admission::Accepted:
                                admitted += QMsg::charge(msg.size());
                                if (admitted >= limit && !waitForSpace(admitted, limit)) [[unlikely]]
                                    exhausted = true;
                                break;
                            case Admission::Invalid:
                                invalid = true;
                                stopFlag.store(true, std::memory_order_release);
                                break;
                            case Admission::Ignored:
                                break;
                        }
                    };
                    for (std::size_t i = 0; i < 16; ++i) {
                        transfer(srb0, false);
                        transfer(srb1, true);
                    }
                    if (!srb0.producerDone.load(std::memory_order_acquire) || !srb0.empty() ||
                        !srb1.producerDone.load(std::memory_order_acquire) || !srb1.empty())
                        allDone = false;
                },
                queue
            );
        }
    } while (!allDone);
    if (invalid)
        return std::unexpected("Invalid raw trade signature during rotation, possible gap");
    if (exhausted)
        return std::unexpected("Collector backlog exhausted " + std::to_string(budget) + " bytes, possible gap");
    return {};
}
