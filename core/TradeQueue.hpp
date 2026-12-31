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
                virtual Admission put(std::string_view msg, std::uint64_t ts, bool cid) = 0;
        };

        class ContinuousListeningStrategy final : public QueueStrategy {
            public:
                explicit ContinuousListeningStrategy(TradeQueue &context):
                    context(context) {
                }
                Admission put(std::string_view msg, std::uint64_t ts, bool cid) override;

            private:
                TradeQueue &context;
        };

        class SwitchingWsStrategy final : public QueueStrategy {
            public:
                explicit SwitchingWsStrategy(TradeQueue &context):
                    context(context) {
                }
                Admission put(std::string_view msg, std::uint64_t ts, bool cid) override;
                static std::string getMsgSigns(std::string_view msg);

            private:
                TradeQueue &context;
        };

        std::deque<QMsg> q;
        bool acceptedCid = false;
        bool notAcceptedCid = true;
        std::atomic<bool> didWsSwitch{false};
        std::string lastMsgSigns;

        explicit TradeQueue(Market market);
        ~TradeQueue();
        TradeQueue(const TradeQueue &) = delete;
        TradeQueue &operator=(const TradeQueue &) = delete;
        static int getInstanceCount();
        static void clearInstances();

        Market getMarket() const;
        void updatePairsN(int n);
        void setContinuousListeningMode();
        void setSwitchingWsMode();
        Admission put(std::string_view msg, std::uint64_t ts, bool cid);
        std::string get();
        std::string getNowait(std::size_t *charge = nullptr);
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
