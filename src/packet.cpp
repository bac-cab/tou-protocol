#include "packet.hpp"

#include <cassert>

namespace tou {

std::vector<std::byte> serialize(const Packet &seg) {
  std::vector<std::byte> data;
  data.reserve(kHeaderSize + seg.payload.size());

  static_assert(sizeof(size_t) == 8);
  auto write8 = [&data](size_t x) {
    for (ssize_t i = 7; i >= 0; --i) {
      data.push_back(std::byte((x >> (i * 8)) & 0xff));
    }
  };

  write8(seg.syn + (seg.ack << 1) + (seg.fin << 2));
  write8(seg.ackNum);
  write8(seg.seqNum);

  data.insert_range(data.end(), seg.payload);
  assert(data.size() == kHeaderSize + seg.payload.size());
  return data;
}

Result<Packet> deserialize(std::span<const std::byte> data) {
  Packet result;
  if (data.size() < kHeaderSize) {
    return std::unexpected(std::make_error_code(std::errc::bad_message));
  }
  auto get8 = [&data]() -> size_t {
    size_t result = 0;
    for (size_t i = 0; i < 8; ++i) {
      result <<= 8;
      result += static_cast<size_t>(data[i]);
    }
    data = data.subspan(8);
    return result;
  };
  auto flags = get8();
  result.syn = flags & (1 << 0);
  result.ack = flags & (1 << 1);
  result.fin = flags & (1 << 2);
  result.ackNum = get8();
  result.seqNum = get8();
  result.payload.insert_range(result.payload.end(), data);

  return result;
}

} // namespace tou
