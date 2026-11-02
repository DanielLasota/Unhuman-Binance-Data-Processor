#pragma once

#include "core/QueuedMessage.hpp"
#include "enums/Market.hpp"
#include <atomic>
#include <mutex>
#include <set>
#include <deque>
#include <map>
#include <memory>
#include <queue>
#include <string>


class DifferenceDepthQueue {
    public:
        class QueueStrategy {
            public:
                virtual ~QueueStrategy() = default;
                virtual void put(std::string_view msg, std::uint64_t ts, bool cid) = 0;
        };

        class ContinuousListeningStrategy final : public QueueStrategy {
            public:
                explicit ContinuousListeningStrategy(DifferenceDepthQueue &context):
                    context(context) {
                }
                void put(std::string_view msg, std::uint64_t ts, bool cid) override;

            private:
                DifferenceDepthQueue &context;
        };

        class SwitchingWsStrategy final : public QueueStrategy {
            public:
                explicit SwitchingWsStrategy(DifferenceDepthQueue &context):
                    context(context) {
                }
                void put(std::string_view msg, std::uint64_t ts, bool cid) override;
                void appendMsgToCompareStruct(bool id, int pairsAmount, std::string_view msg);
                static std::string delEventTs(std::string_view message);
                static bool
                doLastTwoThrowsMatch(int pairsAmount, const std::map<bool, std::deque<std::string>> &twoLastThrows);
                void setNewClientIdAsAccepted();
                void updatePairsAmount(int val);
                std::map<bool, std::deque<std::string>> twoLastThrows;

            private:
                DifferenceDepthQueue &context;
                std::map<bool, int> maxLengths;
        };

        static int getInstanceCount();
        static void clearInstances();
        [[nodiscard]] Market market() const {
            return marketValue;
        }
        void updatePairsN(int n) const;
        void setContinuousListeningMode();
        void setSwitchingWsMode();
        void put(std::string_view msg, std::uint64_t ts, bool cid);
        std::string get();
        std::string getNowait();
        [[nodiscard]] bool empty() const {
            return queue.empty();
        }
        [[nodiscard]] std::size_t qsize() const {
            return queue.size();
        }
        void close() {
            queue.clear();
        }

        std::deque<QueuedMessage> queue;
        std::queue<std::string> *srb;
        bool acceptedCid = false;
        bool notAcceptedCid = true;
        int pairsAmount;
        std::atomic<bool> didWsSwitch{false};

        DifferenceDepthQueue(Market market, int pairsN, std::queue<std::string> *globalQueue = nullptr);
        ~DifferenceDepthQueue();
        DifferenceDepthQueue(const DifferenceDepthQueue &) = delete;
        DifferenceDepthQueue &operator=(const DifferenceDepthQueue &) = delete;

    private:
        mutable std::mutex mutex;
        friend class TestDifferenceDepthQueue;
        inline static std::mutex instancesMutex;
        inline static std::set<const DifferenceDepthQueue *> instances;
        Market marketValue;
        std::shared_ptr<QueueStrategy> strategy;
};
