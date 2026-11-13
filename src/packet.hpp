#pragma once

#include "common.hpp"

namespace tou {

const size_t kHeaderSize = 24;

struct Packet {
  bool syn;
  bool ack;
  size_t ackNum;
  size_t seqNum;
  std::vector<std::byte> payload;
};

std::vector<std::byte> serialize(const Packet &seg);
Result<Packet> deserialize(std::span<const std::byte> data);

} // namespace tou
