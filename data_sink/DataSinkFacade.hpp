#pragma once

#include "enums/DataSinkCfg.hpp"


class BinanceDataSink {
public:
  explicit BinanceDataSink(const DataSinkCfg &cfg);

  void run();
  void stop();

private:
  DataSinkCfg cfg;
};
