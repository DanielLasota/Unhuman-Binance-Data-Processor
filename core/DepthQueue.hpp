#pragma once

#include "core/QMsg.hpp"
#include "enums/Market.hpp"
#include <atomic>
#include <mutex>
#include <set>
#include <deque>
#include <map>
#include <memory>
#include <string>


class DepthQueue {
    public:
        class QueueStrategy {
            public:
                virtual ~QueueStrategy() = default;
                virtual Admission put(std::string_view msg, std::uint64_t ts, bool cid) = 0;
        };

        class ContinuousListeningStrategy final : public QueueStrategy {
            public:
                explicit ContinuousListeningStrategy(DepthQueue &context):
                    context(context) {
                }
                Admission put(std::string_view msg, std::uint64_t ts, bool cid) override;

            private:
                DepthQueue &context;
        };

        class SwitchingWsStrategy final : public QueueStrategy {
            public:
                explicit SwitchingWsStrategy(DepthQueue &context):
                    context(context) {
                }
                Admission put(std::string_view msg, std::uint64_t ts, bool cid) override;
                void appendMsgToCompareStruct(bool id, int pairsAmount, std::string_view msg);
                static std::string delEventTs(std::string_view message);
                static bool
                doLastTwoThrowsMatch(int pairsAmount, const std::map<bool, std::deque<std::string>> &twoLastThrows);
                void setNewClientIdAsAccepted();
                void updatePairsAmount(int val);
                std::map<bool, std::deque<std::string>> twoLastThrows;

            private:
                DepthQueue &context;
                std::map<bool, int> maxLengths;
        };

        std::deque<QMsg> q;
        bool acceptedCid = false;
        bool notAcceptedCid = true;
        int pairsAmount;
        std::atomic<bool> didWsSwitch{false};

        DepthQueue(Market market, int pairsN);
        ~DepthQueue();
        DepthQueue(const DepthQueue &) = delete;
        DepthQueue &operator=(const DepthQueue &) = delete;
        static int getInstanceCount();
        static void clearInstances();

        Market getMarket() const;
        void updatePairsN(int n) const;
        void setContinuousListeningMode();
        void setSwitchingWsMode();
        Admission put(std::string_view msg, std::uint64_t ts, bool cid);
        std::string get();
        std::string getNowait(std::size_t *charge = nullptr);
        bool empty() const;
        std::size_t qsize() const;
        void close();

    private:
        friend class TestDifferenceDepthQueue;

        inline static std::set<const DepthQueue *> instances;
        mutable std::mutex mutex;
        inline static std::mutex instancesMutex;
        Market market;
        std::shared_ptr<QueueStrategy> strategy;
};
