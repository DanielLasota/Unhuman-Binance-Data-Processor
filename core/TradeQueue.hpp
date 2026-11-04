#pragma once

#include "core/QMsg.hpp"
#include "enums/Market.hpp"
#include <atomic>
#include <mutex>
#include <set>
#include <deque>
#include <memory>
#include <queue>
#include <string>


class TradeQueue {
    public:
        class QueueStrategy {
            public:
                virtual ~QueueStrategy() = default;
                virtual void put(std::string_view msg, std::uint64_t ts, bool cid) = 0;
        };

        class ContinuousListeningStrategy final : public QueueStrategy {
            public:
                explicit ContinuousListeningStrategy(TradeQueue &context):
                    context(context) {
                }
                void put(std::string_view msg, std::uint64_t ts, bool cid) override;

            private:
                TradeQueue &context;
        };

        class SwitchingWsStrategy final : public QueueStrategy {
            public:
                explicit SwitchingWsStrategy(TradeQueue &context):
                    context(context) {
                }
                void put(std::string_view msg, std::uint64_t ts, bool cid) override;
                static std::string getMsgSigns(std::string_view msg);

            private:
                TradeQueue &context;
        };

        TradeQueue(Market market, int pairsN, std::queue<std::string> *globalQueue = nullptr);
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
        void put(std::string_view msg, std::uint64_t ts, bool cid);
        std::string get();
        std::string getNowait();
        bool empty() const {
            const std::lock_guard lock(mutex);
            return queue.empty();
        }
        std::size_t qsize() const {
            const std::lock_guard lock(mutex);
            return queue.size();
        }
        void clear() {
            const std::lock_guard lock(mutex);
            queue.clear();
        }
        void close() {
            clear();
        }

        std::deque<QMsg> queue;
        std::queue<std::string> *srb;
        bool acceptedCid = false;
        bool notAcceptedCid = true;
        int pairsAmount;
        std::atomic<bool> didWsSwitch{false};
        std::string lastMsgSigns;

    private:
        mutable std::mutex mutex;
        inline static std::mutex instancesMutex;
        inline static std::set<const TradeQueue *> instances;
        Market marketValue;
        std::shared_ptr<QueueStrategy> strategy;
};
