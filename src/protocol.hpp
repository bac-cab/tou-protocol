#pragma once

#include "common.hpp"

namespace tou {

struct Config {
  Address source;
  Address destination;
  size_t maxSegmentSize = 1460;
  size_t windowSize = 100;
  size_t maxRetries = 5;
  Duration timeout = std::chrono::milliseconds{100};
};

} // namespace tou
