#include "packet.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <limits>

int main() {
  // A fixed wire fixture catches byte-order/layout bugs that a round trip could hide.
  const std::array<unsigned char, 27> wire{
      0, 0, 0, 0, 0, 0, 0, 3,
      1, 2, 3, 4, 5, 6, 7, 8,
      0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
      0, 0x80, 0xff};
  const auto bytes = std::as_bytes(std::span(wire));
  const tou::Packet expected{.syn = true, .ack = true,
                              .ackNum = 0x0102030405060708,
                              .seqNum = 0x1112131415161718,
                              .payload = {std::byte{0}, std::byte{0x80}, std::byte{0xff}}};
  assert(std::ranges::equal(tou::serialize(expected), bytes));
  auto decoded = tou::deserialize(bytes);
  assert(decoded);
  assert(decoded->syn && decoded->ack);
  assert(decoded->ackNum == expected.ackNum && decoded->seqNum == expected.seqNum);
  assert(decoded->payload == expected.payload);

  for (bool syn : {false, true}) {
    for (bool ack : {false, true}) {
      for (bool empty : {false, true}) {
        tou::Packet packet{.syn = syn, .ack = ack,
                           .ackNum = 0, .seqNum = std::numeric_limits<size_t>::max(),
                           .payload = empty ? std::vector<std::byte>{} : expected.payload};
        auto encoded = tou::serialize(packet);
        assert(encoded.size() == tou::kHeaderSize + packet.payload.size());
        auto result = tou::deserialize(encoded);
        assert(result);
        assert(result->syn == syn && result->ack == ack);
        assert(result->ackNum == packet.ackNum && result->seqNum == packet.seqNum);
        assert(result->payload == packet.payload);
      }
    }
  }

  for (size_t size = 0; size < tou::kHeaderSize; ++size) {
    auto result = tou::deserialize(bytes.first(size));
    assert(!result && result.error() == std::errc::bad_message);
  }
}
