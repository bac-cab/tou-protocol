#include <cassert>
#include <random>

#include "tou_connection.hpp"

namespace tou {

Result<void> TouConnection::open() {
  if (auto result = _udpSocket.bind(_config.source); !result) {
    return result;
  }
  _seqNum = std::random_device{}();
  Packet hello = {.syn = true,
                  .ack = false,
                  .ackNum = _ackNum,
                  .seqNum = _seqNum,
                  .payload = {}};
  bool receivedSyn = false;
  for (size_t retry = 0; retry <= _config.maxRetries; ++retry) {
    if (receivedSyn) {
      hello.ack = true;
      hello.ackNum = _ackNum + 1;
    }
    if (auto result = _udpSocket.sendTo(_config.destination, serialize(hello)); !result) {
      return result;
    }

    Result<Packet> incoming;
    while ((incoming = receivePacket())) {
      if (incoming->syn) {
        receivedSyn = true;
        _ackNum = incoming->seqNum;

        Packet ack = makeAck(_ackNum, _seqNum);
        // seq or seq + 1?
        if (!incoming->ack) {
          ack.syn = true;
        }
        if (auto result = _udpSocket.sendTo(_config.destination, serialize(ack)); !result) {
          return result;
        }
      }
      if (receivedSyn && incoming->ack && incoming->ackNum == _seqNum + 1) {
        ++_seqNum;
        return {};
      }
    }
    if (incoming.error() != std::errc::timed_out) {
      return std::unexpected(incoming.error());
    }
  }
  return std::unexpected(std::make_error_code(std::errc::timed_out));
}

Result<void> TouConnection::write(std::span<const std::byte> msg) {
  while (msg.size() > 0) {
    size_t segmentSize = std::min(msg.size(), _config.maxSegmentSize);

    if (auto err = sendSegment(msg.first(segmentSize))) {
      return err;
    }
    msg = msg.subspan(segmentSize);
  }
  return {};
}

Result<Packet> TouConnection::receivePacket() {
  std::vector<std::byte> bytes(kHeaderSize + _config.maxSegmentSize);
  auto result = _udpSocket.receiveSome(bytes);
  if (result) {
    return deserialize({bytes.begin(), *result});
  }
  return std::unexpected(result.error());
}

Result<void> TouConnection::sendSegment(std::span<const std::byte> msg) {
  assert(msg.size() <= _config.maxSegmentSize);
}

Result<size_t> TouConnection::readSome(std::span<std::byte> buf) {}

} // namespace tou
