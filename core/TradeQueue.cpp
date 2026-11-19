#include "core/TradeQueue.hpp"
#include "Exceptions.hpp"
#include "utils/Runtime.hpp"

// #include <iostream>
#include <regex>
#include <stdexcept>


void TradeQueue::ContinuousListeningStrategy::put(std::string_view msg, std::uint64_t ts, bool cid) {
    // std::cout << "ContinuousListeningStrategy::put: " << msg << " cid=" << cid << " whereas accepted cid=" << context.acceptedCid << std::endl;

    if (cid == context.acceptedCid) {
        // std::cout << "  ContinuousListeningStrategy added" << std::endl;
        context.q.push_back({std::string(msg), ts});
    }
}

void TradeQueue::SwitchingWsStrategy::put(std::string_view msg, std::uint64_t ts, bool cid) {
    // std::cout << "SwitchingWsStrategy::put: " << msg << " cid=" << cid << " whereas accepted cid=" << context.acceptedCid << std::endl;

    if (cid == context.acceptedCid)
        context.q.push_back({std::string(msg), ts});
    auto currentMsgSigns = getMsgSigns(msg);
    if (currentMsgSigns == context.lastMsgSigns) {
        // std::cout << "  SwitchingWsStrategy currentMsgSigns=" << currentMsgSigns << " context.lastMsgSigns=" << context.lastMsgSigns << std::endl;
        context.notAcceptedCid = !context.notAcceptedCid;
        context.acceptedCid = !context.acceptedCid;
        context.strategy = std::make_shared<ContinuousListeningStrategy>(context);
        context.didWsSwitch.store(true, std::memory_order_release);
        // std::cout << " SWITCHED!!!" << std::endl;
    }
    context.lastMsgSigns = std::move(currentMsgSigns);
}

std::string TradeQueue::SwitchingWsStrategy::getMsgSigns(std::string_view msg) {
    static const std::regex transactionSignsCompiledPattern(R"pattern("s":"([^"]+)","t":(\d+))pattern");
    std::match_results<std::string_view::const_iterator> match;
    if (!std::regex_search(msg.begin(), msg.end(), match, transactionSignsCompiledPattern))
        throw std::invalid_argument("Trade signature does not match the Python raw-trade schema");
    return "\"s\":\"" + match[1].str() + "\",\"t\":" + match[2].str();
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
    // std::cout << "  TradeQueue::setContinuousListeningMode" << std::endl;
    const std::lock_guard lock(mutex);
    strategy = std::make_shared<ContinuousListeningStrategy>(*this);
}
void TradeQueue::setSwitchingWsMode() {
    // std::cout << "  TradeQueue::setSwitchingWsMode" << std::endl;
    const std::lock_guard lock(mutex);
    strategy = std::make_shared<SwitchingWsStrategy>(*this);
}
void TradeQueue::put(std::string_view msg, std::uint64_t ts, bool cid) {
    const std::lock_guard lock(mutex);
    auto currentStrategy = strategy;
    currentStrategy->put(msg, ts, cid);
}
std::string TradeQueue::get() {
    const std::lock_guard lock(mutex);
    if (q.empty())
        throw std::out_of_range("Empty TradeQueue");
    auto message = q.front();
    auto result = withReceiveTimestamp(message.msg, message.ts);
    q.pop_front();
    return result;
}
std::string TradeQueue::getNowait() {
    return get();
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
