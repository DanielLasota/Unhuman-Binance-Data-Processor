#pragma once

#include "enums/DataSinkCfg.hpp"
#include "data_sink/DataSinkFacade.hpp"
#include <mutex>
#include <vector>

class Observer {
public:
  virtual ~Observer() = default;
  virtual void update(std::string_view message) = 0;
};

class BinanceDataListener {
public:
  explicit BinanceDataListener(const DataSinkCfg &cfg,
                               std::vector<std::shared_ptr<Observer>> initObservers = {});
  ~BinanceDataListener();

  void run();
  void shutdown();
  void attach(std::shared_ptr<Observer> observer);
  void detach(const std::shared_ptr<Observer> &observer);
  void notify(std::string_view message);

private:
  DataSinkCfg cfg;
  std::vector<std::shared_ptr<Observer>> observers;
  std::mutex mutex;
  std::mutex notifyMutex;
  inline static thread_local bool inNotify = false;
  std::unique_ptr<BinanceDataSink> streamService;
};

std::unique_ptr<BinanceDataListener> launchDataListener(const DataSinkCfg &cfg,
                                                        std::vector<std::shared_ptr<Observer>> observers = {});
