#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <mutex>
#include <string>
#include <string_view>

std::uint64_t epochNs();
void pinThread(int cpu,
               bool enabled);
void logMessage(std::string_view message);
bool sleepWithFlagCheck(const std::atomic<bool> &stopFlag,
                        std::chrono::milliseconds duration);
std::string jsonQuote(std::string_view value);
std::string withReceiveTimestamp(std::string_view msg,
                                 std::uint64_t ts);
std::string streamName(std::string_view msg);

inline std::uint64_t roundEpochNsToMs(
  std::uint64_t ns
) {
  return (ns + 500000) / 1000000;
}

inline std::uint64_t roundEpochNsToUs(
  std::uint64_t ns
) {
  return (ns + 500) / 1000;
}

class FailureState {
public:
  void capture();
  void rethrow() const;
  bool failed() const noexcept {
    return hasError.load(std::memory_order_acquire);
  }

private:
  mutable std::mutex mutex;
  std::exception_ptr error;
  std::atomic<bool> hasError{false};
};
