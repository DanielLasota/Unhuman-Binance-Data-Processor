#pragma once

#include <string>
#include <vector>

struct InstrumentMatrix {
  std::vector<std::string> spot{};
  std::vector<std::string> usdMFutures{};
  std::vector<std::string> coinMFutures{};
};
