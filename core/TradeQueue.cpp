#include "core/TradeQueue.hpp"
#include "utils/Runtime.hpp"
#include <regex>
#include <stdexcept>

void TradeQueue::ContinuousListeningStrategy::put(
  std::string_view msg,
  std::uint64_t ts,
  bool cid
) {
  if (cid == context.notAcceptedCid)
    return;
  else if (cid == context.acceptedCid)
    context.queue.push_back({msg, ts});
}

void TradeQueue::SwitchingWsStrategy::put(
  std::string_view msg,
  std::uint64_t ts,
  bool cid
) {
  if (cid == context.acceptedCid)
    context.queue.push_back({msg, ts});
  auto currentMsgSigns = getMsgSigns(msg);
  if (currentMsgSigns == context.lastMsgSigns) {
    context.notAcceptedCid = !context.notAcceptedCid;
    context.acceptedCid = !context.acceptedCid;
    context.didWsSwitch = true;
    context.setContinuousListeningMode();
  }
  context.lastMsgSigns = std::move(currentMsgSigns);
}

std::string TradeQueue::SwitchingWsStrategy::getMsgSigns(
  std::string_view msg
) {
  static const std::regex transactionSignsCompiledPattern(R"pattern("s":"([^"]+)","t":(\d+))pattern");
  std::match_results<std::string_view::const_iterator> match;
  if (!std::regex_search(msg.begin(), msg.end(), match, transactionSignsCompiledPattern))
    throw std::invalid_argument("Trade signature does not match the Python raw-trade schema");
  return "\"s\":\"" + match[1].str() + "\",\"t\":" + match[2].str();
}

TradeQueue::TradeQueue(
  Market market,
  int pairsN
)
    : pairsAmount(pairsN),
      marketValue(market),
      strategy(std::make_shared<ContinuousListeningStrategy>(*this)) {
  if (instances.fetch_add(1) >= 3) {
    instances.fetch_sub(1);
    throw std::runtime_error("Cannot create more than 3 instances of TradeQueue");
  }
}

TradeQueue::~TradeQueue() {
  instances.fetch_sub(1);
}
int TradeQueue::getInstanceCount() {
  return instances.load();
}
void TradeQueue::clearInstances() {
  if (instances.load() != 0)
    throw std::logic_error("Destroy live TradeQueue instances before clearing instances");
}
void TradeQueue::updatePairsN(
  int
) {
}
void TradeQueue::setContinuousListeningMode() {
  strategy = std::make_shared<ContinuousListeningStrategy>(*this);
}
void TradeQueue::setSwitchingWsMode() {
  strategy = std::make_shared<SwitchingWsStrategy>(*this);
}
void TradeQueue::put(
  std::string_view msg,
  std::uint64_t ts,
  bool cid
) {
  auto currentStrategy = strategy;
  currentStrategy->put(msg, ts, cid);
}
std::string TradeQueue::get() {
  if (queue.empty())
    throw std::out_of_range("Empty TradeQueue");
  auto message = queue.front();
  auto result = withReceiveTimestamp(message.msg, message.ts);
  queue.pop_front();
  return result;
}
std::string TradeQueue::getNowait() {
  return get();
}
