#include <cassert>
#include <chrono>
#include <expected>
#include <limits>
#include <memory>
#include <print>
#include <random>

#include "config.hpp"
#include "connection.hpp"
#include "packet.hpp"
#include "packet_trace.hpp"
#include "udp_socket.hpp"

using std::chrono::steady_clock;
using Deadline = steady_clock::time_point;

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
    if (buf.empty()) {
      return 0;
    }

    size_t retries = 0;
    while (_ackNum <= _lastConsumed && retries <= maxRetries()) {
      auto received = receivePacket(timeToDeadline(_ackDeadline));
      if (received) {
        if (auto result = handlePacket(*received); !result) {
          return std::unexpected(result.error());
        }
      } else if (received.error() == std::errc::timed_out) {
        ++retries;
      } else {
        return std::unexpected(received.error());
      }

      retransmitIfNeeded();
    }
    if (retries > maxRetries()) {
      return std::unexpected(std::make_error_code(std::errc::timed_out));
    }

    auto &payload = _recvBuf[(_lastConsumed + 1) % _config.windowSize];
    auto payloadSize = payload.size();
    if (payloadSize > buf.size()) {
      std::copy_n(payload.begin(), buf.size(), buf.begin());
      payload.erase(payload.begin(), payload.begin() + buf.size());
      return buf.size();
    } else {
      ++_lastConsumed;
      std::ranges::copy(payload, buf.begin());
      payload.clear();
      return payloadSize;
    }
  }

  Result<void> open() override {
    if (auto result = _udpSocket.bind(_config.source); !result) {
      return result;
    }
    _seqNum = std::random_device{}();
    Packet hello = {.syn = true, .ack = false, .ackNum = _ackNum, .seqNum = _seqNum, .payload = {}};
    bool receivedSyn = false;
    for (size_t retry = 0; retry <= maxRetries(); ++retry) {
      if (receivedSyn) {
        hello.ack = true;
        hello.ackNum = _ackNum;
      }

      sendPacket(hello);

      Result<Packet> received;
      while ((received = receivePacket(_config.timeout))) {
        if (received->syn) {
          receivedSyn = true;
          _ackNum = received->seqNum;
          _lastConsumed = received->seqNum;
        }
        if (auto result = handlePacket(*received); !result) {
          return std::unexpected(result.error());
        }
        if (receivedSyn && received->ack && received->ackNum == _seqNum) {
          sendAck();
          return {};
        }
      }
      if (received.error() != std::errc::timed_out) {
        return std::unexpected(received.error());
      }
    }
    return std::unexpected(std::make_error_code(std::errc::timed_out));
  }

  ~TouConnection() override = default;

private:
  Result<void> sendSegment(std::span<const std::byte> msg) {
    assert(msg.size() <= _config.maxSegmentSize);

    size_t retries = 0;
    while (_seqNum - _lastAcked >= _config.windowSize && retries <= maxRetries()) {
      auto result = receivePacket(timeToDeadline(_ackDeadline))
                        .and_then([this](auto &&packet) { return handlePacket(packet); });
      if (!result && result.error() == std::errc::timed_out) {
        ++retries;
      } else if (!result) {
        return std::unexpected(result.error());
      }
      retransmitIfNeeded();
    }
    if (retries > maxRetries()) {
      return std::unexpected(std::make_error_code(std::errc::timed_out));
    }

    _sendBuf[(++_seqNum) % _config.windowSize].assign(msg.begin(), msg.end());

    // TODO: this is catastrophically many copies
    std::vector<std::byte> payload;
    payload.insert_range(payload.begin(), msg);
    Packet packet{.syn = false,
                  .ack = true,
                  .fin = false,
                  .ackNum = _ackNum,
                  .seqNum = _seqNum,
                  .payload = std::move(payload)};
    sendPacket(packet);
    return {};
  }

  void sendPacket(const Packet &packet) {
    auto bytes = serialize(packet);
    _udpSocket.sendTo(_config.destination, bytes);
    tracePacket(_config.source, _config.destination, "send", &packet, bytes.size(), std::error_code{});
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
      sendAck(/*syn=*/true);
      return {};
    }
    if (packet.seqNum > _ackNum &&
        packet.seqNum <= _lastConsumed + _config.windowSize &&
        _recvBuf[packet.seqNum % _config.windowSize].empty()) {
      _recvBuf[packet.seqNum % _config.windowSize].assign(packet.payload.begin(), packet.payload.end());
    }
    while (!_recvBuf[(_ackNum + 1) % _config.windowSize].empty() &&
           _ackNum < _lastConsumed + _config.windowSize) {
      ++_ackNum;
    }
    if (packet.seqNum <= _lastConsumed + _config.windowSize && !packet.payload.empty()) {
      sendAck();
    }

    if (packet.ackNum > _lastAcked) {
      if (packet.ackNum > _seqNum) {
        return std::unexpected(std::make_error_code(std::errc::protocol_error));
      }
      _lastAcked = packet.ackNum;
      _ackDeadline = fromNow(_config.timeout);
    }
    if (packet.fin) {
      if (packet.seqNum == _ackNum + 1) {
        ++_ackNum;
        _ackedOthersFin = true;
      }
      sendAck();
    }
    return {};
  }

  void retransmitIfNeeded() {
    if (steady_clock::now() > _ackDeadline) {
      _ackDeadline = fromNow(_config.timeout);
      if (_lastAcked >= _seqNum) {
        sendAck();
      } else {
        auto seqNum = _lastAcked + 1;
        Packet latest{.syn = false,
                      .ack = true,
                      .fin = false,
                      .ackNum = _ackNum,
                      .seqNum = seqNum,
                      .payload = _sendBuf[seqNum % _config.windowSize]};
        sendPacket(latest);
      }
    }
  }

  Result<void> close() override {
    auto receiveUntil = [this](Deadline deadline) -> Result<void> {
      auto received = receivePacket(timeToDeadline(deadline));
      if (!received && received.error() == std::errc::timed_out) {
        return {};
      }
      return received.and_then([this](const Packet &packet) { return handlePacket(packet); });
    };

    const auto drainDeadline = fromNow(_config.closingTimeout);
    while (_lastAcked < _seqNum) {
      if (steady_clock::now() >= drainDeadline) {
        return std::unexpected(std::make_error_code(std::errc::timed_out));
      }
      if (auto result = receiveUntil(std::min(drainDeadline, _ackDeadline)); !result) {
        return result;
      }
      if (_lastAcked < _seqNum && steady_clock::now() < drainDeadline) {
        retransmitIfNeeded();
      }
    }

    ++_seqNum;
    sendFin();
    const auto finDeadline = fromNow(_config.closingTimeout);
    auto retryDue = fromNow(_config.timeout);
    while (_lastAcked < _seqNum || !_ackedOthersFin) {
      if (steady_clock::now() >= finDeadline) {
        return std::unexpected(std::make_error_code(std::errc::timed_out));
      }
      const auto waitUntil = _lastAcked < _seqNum ? std::min(finDeadline, retryDue) : finDeadline;
      if (auto result = receiveUntil(waitUntil); !result) {
        return result;
      }
      const auto now = steady_clock::now();
      if (_lastAcked < _seqNum && now >= retryDue && now < finDeadline) {
        sendFin();
        retryDue = fromNow(_config.timeout);
      }
    }

    // The peer may still be waiting for our ACK of its FIN.
    const auto lingerDeadline = fromNow(_config.closingTimeout + _config.timeout);
    while (steady_clock::now() < lingerDeadline) {
      if (auto result = receiveUntil(lingerDeadline); !result) {
        return result;
      }
    }
    return {};
  }

  void sendFin() {
    Packet fin{.syn = false,
               .ack = true,
               .fin = true,
               .ackNum = _ackNum,
               .seqNum = _seqNum,
               .payload = {}};
    sendPacket(fin);
  }

  void sendAck(bool syn = false) {
    Packet ack{.syn = syn,
               .ack = true,
               .fin = false,
               .ackNum = _ackNum,
               .seqNum = _seqNum,
               .payload = {}};
    sendPacket(ack);
  }

  static Deadline fromNow(Duration timeout) {
    return steady_clock::now() + std::chrono::ceil<steady_clock::duration>(timeout);
  }

  static Duration timeToDeadline(Deadline deadline) {
    Duration remaining = deadline - steady_clock::now();
    return std::max(Duration::zero(), remaining);
  }

  size_t maxRetries() const {
    return _config.maxRetries > 0 ? _config.maxRetries : std::numeric_limits<size_t>::max();
  }

  // Largest number such that we received all packets up to that number
  size_t _ackNum{0};
  // Number of the last packet written by the user
  size_t _seqNum{0};
  // Largest sequence number consumed by the user
  size_t _lastConsumed{0};
  // Largest sequence number acked by peer
  size_t _lastAcked{0};
  // A peer's fin was received and acked
  bool _ackedOthersFin{false};
  Config _config{};
  UdpSocket _udpSocket;
  Deadline _ackDeadline;
  std::vector<bool> _wasAcked;
  std::vector<std::vector<std::byte>> _recvBuf;
  std::vector<std::vector<std::byte>> _sendBuf;
};

} // namespace tou

std::unique_ptr<Connection> Connection::make(Address source, Address dest) {
  return std::make_unique<tou::TouConnection>(tou::Config{.source = source, .destination = dest});
}
