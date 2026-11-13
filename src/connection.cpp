#include <cassert>
#include <chrono>
#include <memory>
#include <random>

#include "connection.hpp"
#include "packet.hpp"
#include "protocol.hpp"
#include "udp_socket.hpp"

namespace tou {

class TouConnection : public Connection {
public:
  TouConnection(Config config) : _config(std::move(config)),
                                 _wasAcked(_config.windowSize),
                                 _recvBuf(_config.windowSize),
                                 _sendBuf(_config.windowSize) {}

  Result<void> write(std::span<const std::byte> msg) override {
    while (msg.size() > 0) {
      size_t segmentSize = std::min(msg.size(), _config.maxSegmentSize);

      if (auto err = sendSegment(msg.first(segmentSize))) {
        return err;
      }
      msg = msg.subspan(segmentSize);
    }
    return {};
  }
  Result<size_t> readSome(std::span<std::byte> buf) override {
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

  Result<void> open() {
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

  ~TouConnection() override;

private:
  Result<void> sendSegment(std::span<const std::byte> msg) {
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

    // TODO: this is catastrophically many copies
    std::vector<std::byte> payload;
    payload.insert_range(payload.begin(), msg);
    Packet packet{.syn = false, .ack = true, .ackNum = _ackNum, .seqNum = _seqNum, .payload = std::move(payload)};
    return _udpSocket.sendTo(_config.destination, serialize(packet));
  }

  Result<Packet> receivePacket(Duration timeout) {
    std::vector<std::byte> bytes(kHeaderSize + _config.maxSegmentSize);
    auto result = _udpSocket.receiveSome(bytes, timeout);
    if (result) {
      return deserialize({bytes.begin(), *result});
    }
    return std::unexpected(result.error());
  }

  Result<void> handlePacket(const Packet &packet) {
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

  Result<void> sendAck(bool syn = false) {
    Packet packet{.syn = syn, .ack = true, .ackNum = _ackNum, .seqNum = _seqNum, .payload = {}};
    if (auto result = _udpSocket.sendTo(_config.destination, serialize(packet)); !result) {
      return std::unexpected(result.error());
    }
    return {};
  }

  Duration timeToDeadline() const {
    Duration remaining = _ackDeadline - std::chrono::steady_clock::now();
    return std::max(Duration::zero(), remaining);
  }

  void updateDeadline() {
    _ackDeadline = std::chrono::steady_clock::now() +
                   std::chrono::ceil<std::chrono::steady_clock::duration>(_config.timeout);
  }

  size_t ackWindow() const;

  // Largest number such that we received all packets up to that number
  size_t _ackNum{0};
  // Number of the last packet written by the user
  size_t _seqNum{0};
  // Largest sequence number sent to the other party
  size_t _lastConsumed{0};
  // Largest sequence number consumed by the user
  size_t _lastAcked{0};
  Config _config{};
  UdpSocket _udpSocket;
  std::chrono::steady_clock::time_point _ackDeadline;
  std::vector<bool> _wasAcked;
  std::vector<std::vector<std::byte>> _recvBuf;
  std::vector<std::vector<std::byte>> _sendBuf;
};

} // namespace tou

std::unique_ptr<Connection> Connection::make() {
  auto connection = std::make_unique<tou::TouConnection>(tou::Config());
  if (!connection) {
    return nullptr;
  }
  if (!connection->open()) {
    return nullptr;
  }
  return connection;
}
