#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <stdexcept>

class SpoolBudget {
    public:
        SpoolBudget(const std::filesystem::path &path, std::uint64_t limit):
            limit(limit) {
            std::filesystem::create_directories(path);
            std::uint64_t initial = 0;
            for (const auto &entry : std::filesystem::directory_iterator(path))
                if (entry.is_regular_file())
                    initial += entry.file_size();
            if (initial > limit)
                throw std::runtime_error("Existing spool exceeds configured budget");
            used.store(initial);
        }
        void reserve(std::uint64_t bytes) {
            auto current = used.load(std::memory_order_relaxed);
            for (;;) {
                if (bytes > limit - current)
                    throw std::runtime_error("Spool byte budget exhausted; archives retained");
                if (used.compare_exchange_weak(current, current + bytes, std::memory_order_relaxed))
                    return;
            }
        }
        void release(std::uint64_t bytes) {
            used.fetch_sub(bytes, std::memory_order_relaxed);
        }

    private:
        const std::uint64_t limit;
        std::atomic<std::uint64_t> used{0};
};
