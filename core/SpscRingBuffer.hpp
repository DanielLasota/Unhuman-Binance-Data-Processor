#pragma once

#include <atomic>
#include <bit>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>
#include <type_traits>

template <class T> class SpscRingBuffer {
public:
    static_assert(std::is_trivially_copyable_v<T>);
    explicit SpscRingBuffer(
        std::size_t capacity
    )
        : capacity(capacity),
          mask(capacity - 1),
          slots(std::make_unique<T[]>(capacity)) {
        if (capacity < 2 || !std::has_single_bit(capacity)) {
            throw std::invalid_argument("SPSC capacity must be a power of two >= 2");
        }
    }

    bool putNowait(
        const T &item
    ) noexcept {
        if (producer.position - producer.cachedRead == capacity) {
            producer.cachedRead = read.load(std::memory_order_acquire);
            if (producer.position - producer.cachedRead == capacity) {
                return false;
            }
        }
        slots[producer.position & mask] = item;
        write.store(++producer.position, std::memory_order_release);
        return true;
    }

    bool getNowait(
        T &item
    ) noexcept {
        if (consumer.position == consumer.cachedWrite) {
            consumer.cachedWrite = write.load(std::memory_order_acquire);
            if (consumer.position == consumer.cachedWrite) {
                return false;
            }
        }
        item = std::move(slots[consumer.position & mask]);
        read.store(++consumer.position, std::memory_order_release);
        return true;
    }

    bool empty() const noexcept {
        return read.load(std::memory_order_acquire) == write.load(std::memory_order_acquire);
    }

private:
    const std::size_t capacity;
    const std::size_t mask;
    std::unique_ptr<T[]> slots;
    alignas(128) std::atomic<std::size_t> write{0};
    alignas(128) std::atomic<std::size_t> read{0};
    struct alignas(
        128
    ) Producer {
        std::size_t position = 0;
        std::size_t cachedRead = 0;
    } producer;
    struct alignas(
        128
    ) Consumer {
        std::size_t position = 0;
        std::size_t cachedWrite = 0;
    } consumer;
};
