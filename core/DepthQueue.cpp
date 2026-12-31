#include "core/DepthQueue.hpp"

#include "Exceptions.hpp"
#include "utils/Runtime.hpp"
#include <set>
#include <stdexcept>


Admission DepthQueue::ContinuousListeningStrategy::put(std::string_view msg, std::uint64_t ts, bool cid) {
    if (cid != context.acceptedCid)
        return Admission::Ignored;
    context.q.push_back({std::string(msg), ts});
    return Admission::Accepted;
}

Admission DepthQueue::SwitchingWsStrategy::put(std::string_view msg, std::uint64_t ts, bool cid) {
    const bool accept = cid == context.acceptedCid;
    if (accept)
        context.q.push_back({std::string(msg), ts});
    appendMsgToCompareStruct(cid, context.pairsAmount, msg);
    if (doLastTwoThrowsMatch(context.pairsAmount, twoLastThrows))
        setNewClientIdAsAccepted();
    return accept ? Admission::Accepted : Admission::Ignored;
}

void DepthQueue::SwitchingWsStrategy::appendMsgToCompareStruct(
    const bool id,
    const int pairsAmount_,
    const std::string_view msg
) {
    auto msgStr = delEventTs(msg);
    maxLengths.try_emplace(id, pairsAmount_);
    auto &msgs = twoLastThrows[id];
    msgs.push_back(std::move(msgStr));
    while (msgs.size() > static_cast<std::size_t>(maxLengths.at(id)))
        msgs.pop_front();
}

std::string DepthQueue::SwitchingWsStrategy::delEventTs(std::string_view message) {
    constexpr std::string_view key = R"("E":)";
    std::string result;
    result.reserve(message.size());
    std::size_t start = 0;
    for (auto pos = message.find(key); pos != message.npos; pos = message.find(key, pos + key.size())) {
        const auto digits = pos + key.size();
        const auto next = message.find_first_not_of("0123456789", digits);
        if (next == digits || next == message.npos || message[next] != ',')
            continue;
        result.append(message.substr(start, pos - start));
        start = next + 1;
    }
    result.append(message.substr(start));
    return result;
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

Admission DepthQueue::put(const std::string_view msg, const std::uint64_t ts, const bool cid) {
    const std::lock_guard lock(mutex);
    const auto currentStrategy = strategy;
    return currentStrategy->put(msg, ts, cid);
}

std::string DepthQueue::get() {
    return getNowait();
}

std::string DepthQueue::getNowait(std::size_t *charge) {
    QMsg message;
    {
        const std::lock_guard lock(mutex);
        if (q.empty())
            throw std::out_of_range("Empty DifferenceDepthQueue");
        message = std::move(q.front());
        q.pop_front();
    }
    if (charge)
        *charge += QMsg::charge(message.msg.size());
    return withReceiveTimestamp(message.msg, message.ts);
}

Market DepthQueue::getMarket() const {
    return market;
}

bool DepthQueue::empty() const {
    const std::lock_guard lock(mutex);
    return q.empty();
}

std::size_t DepthQueue::qsize() const {
    const std::lock_guard lock(mutex);
    return q.size();
}

void DepthQueue::close() {
    const std::lock_guard lock(mutex);
    q.clear();
}
