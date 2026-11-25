#include <cassert>
#include <chrono>
#include <expected>
#include <memory>
#include <random>
#include <print>

#include "connection.hpp"
#include "packet.hpp"
#include "packet_trace.hpp"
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
      if (auto result = sendSegment(msg.first(segmentSize)); !result) {
        return result;
      }
      msg = msg.subspan(segmentSize);
    }
    return {};
  }

  Result<size_t> readSome(std::span<std::byte> buf) override {
    size_t retries = 0;
    while (_ackNum <= _lastConsumed && retries <= _config.maxRetries) {
      auto received = receivePacket(_config.timeout);
      if (!received && received.error() == std::errc::timed_out) {
        if (auto sent = resendLatest(); !sent) {
          return std::unexpected(sent.error());
        }
        ++retries;
        continue;
      }
      if (!received) {
        return std::unexpected(received.error());
      }
      if (auto result = handlePacket(*received); !result) {
        return std::unexpected(result.error());
      }
    }
    if (retries > _config.maxRetries) {
      return std::unexpected(std::make_error_code(std::errc::timed_out));
    }

    auto &payload = _recvBuf[(++_lastConsumed) % _config.windowSize];
    auto payloadSize = payload.size();
    std::ranges::copy(payload, buf.begin());
    payload.clear();
    return payloadSize;
  }

  Result<void> open() override {
    if (auto result = _udpSocket.bind(_config.source); !result) {
      return result;
    }
    _seqNum = std::random_device{}();
    Packet hello = {.syn = true, .ack = false, .ackNum = _ackNum, .seqNum = _seqNum, .payload = {}};
    bool receivedSyn = false;
    for (size_t retry = 0; retry <= _config.maxRetries; ++retry) {
      if (receivedSyn) {
        hello.ack = true;
        hello.ackNum = _ackNum;
      }
      if (auto result = sendPacket(hello); !result) {
        return result;
      }

      Result<Packet> incoming;
      while ((incoming = receivePacket(_config.timeout))) {
        if (incoming->syn) {
          receivedSyn = true;
          _ackNum = incoming->seqNum;
          _lastConsumed = incoming->seqNum;
        }
        if (auto result = handlePacket(*incoming); !result) {
          return std::unexpected(result.error());
        }
        if (receivedSyn && incoming->ack && incoming->ackNum == _seqNum) {
          return {};
        }
      }
      if (incoming.error() != std::errc::timed_out) {
        return std::unexpected(incoming.error());
      }
    }
    return std::unexpected(std::make_error_code(std::errc::timed_out));
  }

  ~TouConnection() override = default;

private:
  Result<void> sendSegment(std::span<const std::byte> msg) {
    assert(msg.size() <= _config.maxSegmentSize);

    size_t retries = 0;
    while (_seqNum - _lastAcked >= _config.windowSize && retries <= _config.maxRetries) {
      auto result = receivePacket(timeToDeadline())
                        .and_then([this](auto &&packet) { return handlePacket(packet); });
      if (!result && result.error() == std::errc::timed_out) {
        if (auto sent = resendLatest(); !sent) {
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
    return sendPacket(packet);
  }

  Result<void> sendPacket(const Packet &packet) {
    auto bytes = serialize(packet);
    auto result = _udpSocket.sendTo(_config.destination, bytes);
    tracePacket(_config.source, _config.destination, "send", &packet, bytes.size(),
                result ? std::error_code{} : result.error());
    return result;
  }

  Result<Packet> receivePacket(Duration timeout) {
    std::vector<std::byte> bytes(kHeaderSize + _config.maxSegmentSize);
    auto result = _udpSocket.receiveSome(bytes, timeout);
    if (!result) {
      return std::unexpected(result.error());
    }
    auto packet = deserialize({bytes.data(), *result});
    tracePacket(_config.source, _config.destination, "recv", packet ? &*packet : nullptr,
                *result, packet ? std::error_code{} : packet.error());
    return packet;
  }

  Result<void> handlePacket(const Packet &packet) {
    if (packet.syn && !packet.ack) {
      return sendAck(/*syn=*/true);
    }
    if (packet.ack && packet.seqNum <= _ackNum && !packet.payload.empty()) {
      if (auto sent = sendAck(); !sent) {
        return std::unexpected(sent.error());
      }
    }
    if (packet.seqNum > _ackNum &&
        packet.seqNum <= _lastConsumed + _config.windowSize &&
        _recvBuf[packet.seqNum % _config.windowSize].empty()) {
      _recvBuf[packet.seqNum % _config.windowSize].assign(packet.payload.begin(), packet.payload.end());
    }
    while (!_recvBuf[(_ackNum + 1) % _config.windowSize].empty() &&
           _ackNum <= _lastConsumed + _config.windowSize) {
      ++_ackNum;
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

  Result<void> resendLatest() {
    auto seqNum = std::min(_lastAcked + 1, _seqNum);
    Packet latest{.syn = false,
                  .ack = true,
                  .ackNum = _ackNum,
                  .seqNum = seqNum,
                  .payload = _sendBuf[seqNum % _config.windowSize]};
    return sendPacket(latest);
  }

  // Finish gracefully, ensuring the other side receives all the packets sent so far
  Result<void> close() override {
    Packet fin{.syn = false, .ack = true, .fin = true, .ackNum = _ackNum, .seqNum = _seqNum, .payload = {}};
    if (auto sent = sendPacket(fin); !sent) {
      return std::unexpected(sent.error());
    }
    size_t retries = 0;
    while (retries <= _config.maxRetries) {
      auto received = receivePacket(_config.timeout);
      if (!received && received.error() == std::errc::timed_out) {
        if (auto sent = sendPacket(fin); !sent) {
          return std::unexpected(sent.error());
        }
        ++retries;
        continue;
      }
      if (!received) {
        return std::unexpected(received.error());
      }
      if (received->fin && received->ack) {
        return {};
      }
      if (auto result = handlePacket(*received); !result) {
        return std::unexpected(result.error());
      }
    }
    return std::unexpected(std::make_error_code(std::errc::timed_out));
  }

  Result<void> sendAck(bool syn = false) {
    Packet packet{.syn = syn, .ack = true, .ackNum = _ackNum, .seqNum = _seqNum, .payload = {}};
    if (auto result = sendPacket(packet); !result) {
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

std::unique_ptr<Connection> Connection::make(Address source, Address dest) {
  return std::make_unique<tou::TouConnection>(tou::Config{.source = source, .destination = dest});
}
