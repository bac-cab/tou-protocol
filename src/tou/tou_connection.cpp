#include <cassert>
#include <chrono>
#include <random>

#include "tou/protocol.hpp"
#include "tou_connection.hpp"

namespace tou {

Result<void> TouConnection::open() {
  if (auto result = _udpSocket.bind(_config.source); !result) {
    return result;
  }
  _seqNum = std::random_device{}();
  Packet hello = {.syn = true, .ack = false, .ackNum = _ackNum, .seqNum = _seqNum, .payload = {}};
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
    while ((incoming = receivePacket(_config.timeout))) {
      if (incoming->syn) {
        receivedSyn = true;
        _ackNum = incoming->seqNum;
      }
      if (auto result = handlePacket(*incoming); !result) {
        return std::unexpected(result.error());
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

Result<Packet> TouConnection::receivePacket(Duration timeout) {
  std::vector<std::byte> bytes(kHeaderSize + _config.maxSegmentSize);
  auto result = _udpSocket.receiveSome(bytes, timeout);
  if (result) {
    return deserialize({bytes.begin(), *result});
  }
  return std::unexpected(result.error());
}

Result<void> TouConnection::handlePacket(const Packet &packet) {
  if (packet.syn && !packet.ack) {
    return sendAck(/*syn=*/true);
  }
  if (packet.seqNum > _ackNum &&
      packet.seqNum <= _lastConsumed + _config.windowSize &&
      _recvBuf[packet.seqNum % _config.windowSize].empty()) {
    _recvBuf[packet.seqNum % _config.windowSize].assign(packet.payload.begin(), packet.payload.end());
  }
  while (!_recvBuf[(_ackNum + 1) % _config.windowSize].empty() &&
         _ackNum < _lastConsumed + _config.windowSize) {
    _recvBuf[(++_ackNum) % _config.windowSize].clear();
  }

  if (packet.ackNum > _lastAcked) {
    if (packet.ackNum > _seqNum) {
      return std::unexpected(std::make_error_code(std::errc::protocol_error));
    }
    _lastAcked = packet.ackNum;
    updateDeadline();
  }
  return {};
}

Result<void> TouConnection::sendAck(bool syn = false) {
  Packet packet{.syn = syn, .ack = true, .ackNum = _ackNum, .seqNum = _seqNum, .payload = {}};
  if (auto result = _udpSocket.sendTo(_config.destination, serialize(packet)); !result) {
    return std::unexpected(result.error());
  }
  return {};
}

Result<void> TouConnection::sendSegment(std::span<const std::byte> msg) {
  assert(msg.size() <= _config.maxSegmentSize);

  size_t retries = 0;
  while (_seqNum - _lastAcked >= _config.windowSize && retries <= _config.maxRetries) {
    auto result = receivePacket(timeToDeadline())
                      .and_then([this](auto &&packet) { return handlePacket(packet); });
    if (!result && result.error() == std::errc::timed_out) {
      Packet packet{.syn = false,
                    .ack = true,
                    .ackNum = _ackNum,
                    .seqNum = _lastAcked + 1,
                    .payload = _sendBuf[(_lastAcked + 1) % _config.windowSize]};
      if (auto result = _udpSocket.sendTo(_config.destination, serialize(packet)); !result) {
        return result;
      }
      updateDeadline();
      ++retries;
    }
    if (!result) {
      return std::unexpected(result.error());
    }
  }

  _sendBuf[(++_seqNum) % _config.windowSize].assign(msg.begin(), msg.end());

  Packet packet{.syn = false, .ack = true, .ackNum = _ackNum, .seqNum = _seqNum, .payload = msg};
  return _udpSocket.sendTo(_config.destination, serialize(packet));
}

void TouConnection::updateDeadline() {
  _ackDeadline = std::chrono::steady_clock::now() +
                 std::chrono::ceil<std::chrono::steady_clock::duration>(_config.timeout);
}

Duration TouConnection::timeToDeadline() const {
  Duration remaining = _ackDeadline - std::chrono::steady_clock::now();
  return std::max(Duration::zero(), remaining);
}

Result<size_t> TouConnection::readSome(std::span<std::byte> buf) {
  size_t retries = 0;
  while (_ackNum <= _lastConsumed && retries <= _config.maxRetries) {
    auto packet = receivePacket(_config.timeout);
    if (!packet && packet.error() == std::errc::timed_out) {
      if (auto result = sendAck(); !result) {
        return std::unexpected(result.error());
      }
      ++retries;
      continue;
    }
    if (!packet) {
      return std::unexpected(packet.error());
    }
    if (auto result = handlePacket(*packet); !result) {
      return std::unexpected(result.error());
    }
  }
  if (retries > _config.maxRetries) {
    return std::unexpected(std::make_error_code(std::errc::timed_out));
  }

  auto &payload = _recvBuf[_lastConsumed++];
  std::copy(payload.begin(), payload.end(), buf.begin());
  return payload.size();
}

} // namespace tou
