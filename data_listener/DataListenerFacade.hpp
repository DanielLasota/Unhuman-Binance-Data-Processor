#pragma once

#include "enums/DataSinkCfg.hpp"

class BinanceDataListener {
public:
  explicit BinanceDataListener(const DataSinkCfg &cfg);

  void run();
  void shutdown();

private:
  DataSinkCfg cfg;
};
