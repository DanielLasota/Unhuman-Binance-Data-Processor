#include "data_listener/DataListenerFacade.hpp"
#include <algorithm>

BinanceDataListener::BinanceDataListener(
    const DataSinkCfg &cfg,
    std::vector<std::shared_ptr<Observer>> initObservers
)
    : cfg(cfg),
      observers(std::move(initObservers)) {
    for (const auto &observer : observers) {
        if (!observer)
            throw std::invalid_argument("Observer must not be null");
    }
    this->cfg.saveTarget = SaveTargetEnum::ListenOnlyForTestPurposes;
    streamService = std::make_unique<BinanceDataSink>(this->cfg, [this](std::string_view message) {
        notify(message);
    });
}
BinanceDataListener::~BinanceDataListener() {
    try {
        shutdown();
    } catch (...) {
    }
}
void BinanceDataListener::attach(
    std::shared_ptr<Observer> observer
) {
    if (!observer)
        throw std::invalid_argument("Observer must not be null");
    const std::lock_guard lock(mutex);
    observers.push_back(std::move(observer));
}
void BinanceDataListener::detach(
    const std::shared_ptr<Observer> &observer
) {
    const std::lock_guard lock(mutex);
    auto it = std::ranges::find(observers, observer);
    if (it == observers.end())
        throw std::invalid_argument("Observer is not attached");
    observers.erase(it);
}
void BinanceDataListener::notify(
    std::string_view message
) {
    const std::lock_guard serial(notifyMutex);
    std::vector<std::shared_ptr<Observer>> current;
    {
        const std::lock_guard lock(mutex);
        current = observers;
    }
    inNotify = true;
    try {
        for (const auto &observer : current)
            observer->update(message);
    } catch (...) {
        inNotify = false;
        throw;
    }
    inNotify = false;
}
void BinanceDataListener::run() {
    streamService->run();
}
void BinanceDataListener::shutdown() {
    if (inNotify) {
        streamService->requestStop();
        return;
    }
    streamService->stop();
}
std::unique_ptr<BinanceDataListener> launchDataListener(
    const DataSinkCfg &cfg,
    std::vector<std::shared_ptr<Observer>> observers
) {
    auto listener = std::make_unique<BinanceDataListener>(cfg, std::move(observers));
    listener->run();
    return listener;
}
