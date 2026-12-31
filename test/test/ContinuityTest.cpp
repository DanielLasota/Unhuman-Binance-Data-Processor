#include "core/Continuity.hpp"
#include <cassert>
#include <thread>


int main() {
    using enum Continuity::Result;
    using enum Market;
    Continuity restarted;
    assert(!restarted.beginSnapshot());
    restarted.requestSnapshot();
    assert(restarted.beginSnapshot());
    restarted.requestSnapshot();
    restarted.finishSnapshot(100);
    restarted.requestSnapshot();
    assert(!restarted.beginSnapshot());
    assert(restarted.depth(Spot, 95, 98, 0, true) == Continuous);
    assert(restarted.depth(Spot, 99, 105, 0, true) == Recovered);
    restarted.requestSnapshot();
    assert(restarted.beginSnapshot());
    restarted.finishSnapshot(104);
    assert(restarted.depth(Spot, 106, 109, 0, true) == Stale);
    assert(restarted.beginSnapshot());
    Continuity spot;
    assert(spot.trade(0) && spot.trade(1));
    assert(!spot.trade(1) && !spot.trade(3) && spot.trade(4));
    assert(spot.depth(Spot, 50, 55, 0, true) == Continuous);
    assert(spot.depth(Spot, 54, 60, 0, true) == Continuous);
    assert(spot.depth(Spot, 62, 63, 0, false) == Gap);
    assert(!spot.beginSnapshot());
    assert(spot.depth(Spot, 64, 65, 0, true) == Continuous);
    assert(spot.depth(Spot, 64, 65, 0, true) == Gap);
    assert(spot.beginSnapshot() && !spot.beginSnapshot());
    spot.finishSnapshot(60);
    assert(spot.depth(Spot, 66, 67, 0, true) == Stale);
    assert(spot.beginSnapshot());
    spot.finishSnapshot(std::nullopt);
    assert(spot.beginSnapshot());
    spot.finishSnapshot(70);
    assert(spot.depth(Spot, 68, 70, 0, true) == Continuous);
    assert(spot.depth(Spot, 71, 74, 0, true) == Recovered);
    assert(!spot.beginSnapshot());
    assert(spot.depth(Spot, UINT64_MAX, UINT64_MAX, 0, true) == Gap);
    assert(spot.depth(Spot, 1, 3, 0, true) == Gap);

    Continuity futures;
    assert(futures.depth(UsdMFutures, 10, 15, 8, true) == Continuous);
    assert(futures.depth(UsdMFutures, 1000, 1010, 15, true) == Continuous);
    assert(futures.depth(UsdMFutures, 1011, 1015, 1009, true) == Gap);
    assert(futures.beginSnapshot());
    assert(futures.depth(UsdMFutures, 1016, 1017, 1009, true) == Gap);
    futures.finishSnapshot(1019);
    assert(futures.beginSnapshot());
    futures.finishSnapshot(1019);
    assert(futures.depth(UsdMFutures, 1020, 1040, 1017, true) == Stale);
    assert(futures.beginSnapshot());
    futures.finishSnapshot(1060);
    assert(futures.depth(UsdMFutures, 1050, 1059, 1040, true) == Continuous);
    assert(futures.depth(UsdMFutures, 1060, 1060, 1059, true) == Recovered);
    assert(futures.depth(UsdMFutures, 1080, 1090, 1060, true) == Continuous);

    Continuity concurrent;
    std::atomic<unsigned> ready{};
    constexpr unsigned iterations = 5000;
    std::jthread snapshot([&] {
        for (unsigned i = 1; i <= iterations; ++i) {
            while (!concurrent.beginSnapshot())
                std::this_thread::yield();
            concurrent.finishSnapshot(4 * i);
            ready.store(i, std::memory_order_release);
        }
    });
    assert(concurrent.depth(Spot, 1, 1, 0, true) == Continuous);
    for (unsigned i = 1; i <= iterations; ++i) {
        assert(concurrent.depth(Spot, 4 * i, 4 * i, 0, true) == Gap);
        while (ready.load(std::memory_order_acquire) != i)
            std::this_thread::yield();
        assert(concurrent.depth(Spot, 4 * i + 1, 4 * i + 1, 0, true) == Recovered);
    }
}
