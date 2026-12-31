#include "core/TradeQueue.hpp"
#include "Exceptions.hpp"
#include "utils/Runtime.hpp"

#include <stdexcept>


Admission TradeQueue::ContinuousListeningStrategy::put(std::string_view msg, std::uint64_t ts, bool cid) {
    if (cid != context.acceptedCid)
        return Admission::Ignored;
    context.q.push_back({std::string(msg), ts});
    return Admission::Accepted;
}

Admission TradeQueue::SwitchingWsStrategy::put(std::string_view msg, std::uint64_t ts, bool cid) {
    auto signature = getMsgSigns(msg);
    if (signature.empty())
        return Admission::Invalid;
    const bool accept = cid == context.acceptedCid;
    if (accept)
        context.q.push_back({std::string(msg), ts});
    if (signature == context.lastMsgSigns) {
        context.notAcceptedCid = !context.notAcceptedCid;
        context.acceptedCid = !context.acceptedCid;
        context.strategy = std::make_shared<ContinuousListeningStrategy>(context);
        context.didWsSwitch.store(true, std::memory_order_release);
    }
    context.lastMsgSigns = std::move(signature);
    return accept ? Admission::Accepted : Admission::Ignored;
}

std::string TradeQueue::SwitchingWsStrategy::getMsgSigns(std::string_view msg) {
    constexpr std::string_view symbol = R"("s":")";
    constexpr std::string_view trade = R"(","t":)";
    for (auto pos = msg.find(symbol); pos != msg.npos; pos = msg.find(symbol, pos + 1)) {
        const auto begin = pos + symbol.size();
        const auto end = msg.find('"', begin);
        if (end == msg.npos)
            break;
        if (end == begin || !msg.substr(end).starts_with(trade))
            continue;
        const auto digits = end + trade.size();
        const auto next = msg.find_first_not_of("0123456789", digits);
        if (digits < msg.size() && next != digits)
            return std::string(msg.substr(pos, next - pos));
    }
    return {};
}

TradeQueue::TradeQueue(Market market):
    market(market),
    strategy(std::make_shared<ContinuousListeningStrategy>(*this)) {
    const std::lock_guard lock(instancesMutex);
    if (instances.size() >= 3) {
        throw ClassInstancesAmountLimitException("Cannot create more than 3 instances of TradeQueue");
    }
    instances.insert(this);
}

TradeQueue::~TradeQueue() {
    const std::lock_guard lock(instancesMutex);
    instances.erase(this);
}
int TradeQueue::getInstanceCount() {
    const std::lock_guard lock(instancesMutex);
    return static_cast<int>(instances.size());
}
void TradeQueue::clearInstances() {
    const std::lock_guard lock(instancesMutex);
    instances.clear();
}
void TradeQueue::updatePairsN(int) {
}
void TradeQueue::setContinuousListeningMode() {
    const std::lock_guard lock(mutex);
    strategy = std::make_shared<ContinuousListeningStrategy>(*this);
}
void TradeQueue::setSwitchingWsMode() {
    const std::lock_guard lock(mutex);
    strategy = std::make_shared<SwitchingWsStrategy>(*this);
}
Admission TradeQueue::put(std::string_view msg, std::uint64_t ts, bool cid) {
    const std::lock_guard lock(mutex);
    auto currentStrategy = strategy;
    return currentStrategy->put(msg, ts, cid);
}
std::string TradeQueue::get() {
    return getNowait();
}

std::string TradeQueue::getNowait(std::size_t *charge) {
    QMsg message;
    {
        const std::lock_guard lock(mutex);
        if (q.empty())
            throw std::out_of_range("Empty TradeQueue");
        message = std::move(q.front());
        q.pop_front();
    }
    if (charge)
        *charge += QMsg::charge(message.msg.size());
    return withReceiveTimestamp(message.msg, message.ts);
}

Market TradeQueue::getMarket() const {
    return market;
}

bool TradeQueue::empty() const {
    const std::lock_guard lock(mutex);
    return q.empty();
}

std::size_t TradeQueue::qsize() const {
    const std::lock_guard lock(mutex);
    return q.size();
}

void TradeQueue::clear() {
    const std::lock_guard lock(mutex);
    q.clear();
}

void TradeQueue::close() {
    clear();
}
