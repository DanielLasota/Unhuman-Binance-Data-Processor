#pragma once

#include "core/QMsg.hpp"
#include "enums/Market.hpp"
#include <atomic>
#include <mutex>
#include <set>
#include <deque>
#include <memory>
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

        std::deque<QMsg> queue;
        bool acceptedCid = false;
        bool notAcceptedCid = true;
        int pairsAmount;
        std::atomic<bool> didWsSwitch{false};
        std::string lastMsgSigns;

        TradeQueue(Market market, int pairsN);
        ~TradeQueue();
        TradeQueue(const TradeQueue &) = delete;
        TradeQueue &operator=(const TradeQueue &) = delete;
        static int getInstanceCount();
        static void clearInstances();

        Market getMarket() const;
        void updatePairsN(int n);
        void setContinuousListeningMode();
        void setSwitchingWsMode();
        void put(std::string_view msg, std::uint64_t ts, bool cid);
        std::string get();
        std::string getNowait();
        bool empty() const;
        std::size_t qsize() const;
        void clear();
        void close();

    private:
        inline static std::set<const TradeQueue *> instances;
        mutable std::mutex mutex;
        inline static std::mutex instancesMutex;
        Market market;
        std::shared_ptr<QueueStrategy> strategy;
};
