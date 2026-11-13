#pragma once

#include "common.hpp"

namespace tou {

const size_t kHeaderSize = 24;

struct Packet {
  bool syn;
  bool ack;
  size_t ackNum;
  size_t seqNum;
  std::span<const std::byte> payload;
};

std::vector<std::byte> serialize(const Packet &seg);
Result<Packet> deserialize(std::span<const std::byte> data);

struct Config {
  Address source;
  Address destination;
  size_t maxSegmentSize = 1460;
  size_t windowSize = 100;
  size_t maxRetries = 10;
  Duration timeout = std::chrono::milliseconds{1000};
};

} // namespace tou
