#pragma once

#include "core/QueuedMessage.hpp"
#include "enums/Market.hpp"
#include <atomic>
#include <deque>
#include <memory>
#include <string>

class TradeQueue {
public:
  class QueueStrategy {
  public:
    virtual ~QueueStrategy() = default;
    virtual void put(std::string_view msg,
                     std::uint64_t ts,
                     bool cid) = 0;
  };
  class ContinuousListeningStrategy final : public QueueStrategy {
  public:
    explicit ContinuousListeningStrategy(
      TradeQueue &context
    )
        : context(context) {
    }
    void put(std::string_view msg,
             std::uint64_t ts,
             bool cid) override;

  private:
    TradeQueue &context;
  };
  class SwitchingWsStrategy final : public QueueStrategy {
  public:
    explicit SwitchingWsStrategy(
      TradeQueue &context
    )
        : context(context) {
    }
    void put(std::string_view msg,
             std::uint64_t ts,
             bool cid) override;
    static std::string getMsgSigns(std::string_view msg);

  private:
    TradeQueue &context;
  };

  TradeQueue(Market market,
             int pairsN);
  ~TradeQueue();
  TradeQueue(const TradeQueue &) = delete;
  TradeQueue &operator=(const TradeQueue &) = delete;
  static int getInstanceCount();
  static void clearInstances();
  Market market() const {
    return marketValue;
  }
  void updatePairsN(int n);
  void setContinuousListeningMode();
  void setSwitchingWsMode();
  void put(std::string_view msg,
           std::uint64_t ts,
           bool cid);
  std::string get();
  std::string getNowait();
  bool empty() const {
    return queue.empty();
  }
  std::size_t qsize() const {
    return queue.size();
  }
  void clear() {
    queue.clear();
  }
  void close() {
    clear();
  }

  std::deque<QueuedMessage> queue;
  bool acceptedCid = false;
  bool notAcceptedCid = true;
  int pairsAmount;
  bool didWsSwitch = false;
  std::string lastMsgSigns;

private:
  inline static std::atomic<int> instances{0};
  Market marketValue;
  std::shared_ptr<QueueStrategy> strategy;
};
