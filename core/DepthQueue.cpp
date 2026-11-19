#include "core/DepthQueue.hpp"

#include "Exceptions.hpp"
#include "utils/Runtime.hpp"
#include <regex>
#include <set>
#include <stdexcept>


void DepthQueue::ContinuousListeningStrategy::put(const std::string_view msg, const std::uint64_t ts, const bool cid) {
    if (cid != context.acceptedCid)
        return;

    context.queue.push_back({std::string(msg), ts});
}

void DepthQueue::SwitchingWsStrategy::put(const std::string_view msg, const std::uint64_t ts, const bool cid) {
    if (cid == context.acceptedCid)
        context.queue.push_back({std::string(msg), ts});
    appendMsgToCompareStruct(cid, context.pairsAmount, msg);
    if (doLastTwoThrowsMatch(context.pairsAmount, twoLastThrows))
        setNewClientIdAsAccepted();
}

void DepthQueue::SwitchingWsStrategy::appendMsgToCompareStruct(
    const bool id,
    int pairsAmount,
    const std::string_view msg
) {
    auto msgStr = delEventTs(msg);
    maxLengths.try_emplace(id, pairsAmount);
    auto &msgs = twoLastThrows[id];
    msgs.push_back(std::move(msgStr));
    while (msgs.size() > static_cast<std::size_t>(maxLengths.at(id)))
        msgs.pop_front();
}

std::string DepthQueue::SwitchingWsStrategy::delEventTs(std::string_view message) {
    static const std::regex eventTimestampCompiledPattern(R"("E":\d+,)");
    return std::regex_replace(std::string(message), eventTimestampCompiledPattern, "");
}

bool DepthQueue::SwitchingWsStrategy::doLastTwoThrowsMatch(
    const int pairsAmount,
    const std::map<bool, std::deque<std::string>> &twoLastThrows
) {
    if (twoLastThrows.size() < 2)
        return false;

    const auto &lastThrow = twoLastThrows.begin()->second;
    const auto &secondLastThrow = std::next(twoLastThrows.begin())->second;

    if (lastThrow.size() != static_cast<std::size_t>(pairsAmount) ||
        secondLastThrow.size() != static_cast<std::size_t>(pairsAmount))
        return false;

    std::set<std::string> lastThrowStreamsSet;
    std::set<std::string> secondLastThrowStreamsSet;

    for (const auto &entry : lastThrow)
        lastThrowStreamsSet.insert(streamName(entry));

    for (const auto &entry : secondLastThrow)
        secondLastThrowStreamsSet.insert(streamName(entry));

    if (lastThrowStreamsSet.size() != static_cast<std::size_t>(pairsAmount) ||
        secondLastThrowStreamsSet.size() != static_cast<std::size_t>(pairsAmount))
        return false;

    return lastThrow == secondLastThrow;
}

void DepthQueue::SwitchingWsStrategy::setNewClientIdAsAccepted() {
    context.acceptedCid = !context.acceptedCid;
    context.notAcceptedCid = !context.notAcceptedCid;
    twoLastThrows.clear();
    context.strategy = std::make_shared<ContinuousListeningStrategy>(context);
    context.didWsSwitch.store(true, std::memory_order_release);
}

void DepthQueue::SwitchingWsStrategy::updatePairsAmount(int val) {
    if (val < 0)
        throw std::invalid_argument("Negative deque length");
    for (auto &[key, messages] : twoLastThrows) {
        maxLengths[key] = val;
        while (messages.size() > static_cast<std::size_t>(val))
            messages.pop_front();
    }
}

DepthQueue::DepthQueue(const Market market, const int pairsN):
    pairsAmount(pairsN),
    market(market),
    strategy(std::make_shared<ContinuousListeningStrategy>(*this)) {
    if (pairsN < 0)
        throw std::invalid_argument("Negative deque length");
    const std::lock_guard lock(instancesMutex);
    if (instances.size() >= 3) {
        throw ClassInstancesAmountLimitException("Cannot create more than 3 instances of DifferenceDepthQueue");
    }
    instances.insert(this);
}

DepthQueue::~DepthQueue() {
    const std::lock_guard lock(instancesMutex);
    instances.erase(this);
}

int DepthQueue::getInstanceCount() {
    const std::lock_guard lock(instancesMutex);
    return static_cast<int>(instances.size());
}

void DepthQueue::clearInstances() {
    const std::lock_guard lock(instancesMutex);
    instances.clear();
}

void DepthQueue::updatePairsN(const int n) const {
    const std::lock_guard lock(mutex);
    if (auto *switching = dynamic_cast<SwitchingWsStrategy *>(strategy.get()))
        switching->updatePairsAmount(n);
}

void DepthQueue::setContinuousListeningMode() {
    const std::lock_guard lock(mutex);
    strategy = std::make_shared<ContinuousListeningStrategy>(*this);
}

void DepthQueue::setSwitchingWsMode() {
    const std::lock_guard lock(mutex);
    strategy = std::make_shared<SwitchingWsStrategy>(*this);
}

void DepthQueue::put(const std::string_view msg, const std::uint64_t ts, const bool cid) {
    const std::lock_guard lock(mutex);
    const auto currentStrategy = strategy;
    currentStrategy->put(msg, ts, cid);
}

std::string DepthQueue::get() {
    const std::lock_guard lock(mutex);
    if (queue.empty())
        throw std::out_of_range("Empty DifferenceDepthQueue");
    auto msg = queue.front();
    auto result = withReceiveTimestamp(msg.msg, msg.ts);
    queue.pop_front();
    return result;
}

std::string DepthQueue::getNowait() {
    return get();
}

Market DepthQueue::getMarket() const {
    return market;
}

bool DepthQueue::empty() const {
    const std::lock_guard lock(mutex);
    return queue.empty();
}

std::size_t DepthQueue::qsize() const {
    const std::lock_guard lock(mutex);
    return queue.size();
}

void DepthQueue::close() {
    const std::lock_guard lock(mutex);
    queue.clear();
}
