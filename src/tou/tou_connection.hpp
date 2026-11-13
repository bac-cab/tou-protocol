#pragma once

#include "connection.hpp"
#include "protocol.hpp"
#include "udp_socket.hpp"

namespace tou {

// Tou (Tcp-Over-Udp)
class TouConnection : public IConnection {
public:
  TouConnection(Config config) : _config(std::move(config)),
                                 _wasAcked(_config.windowSize),
                                 _recvBuf(_config.windowSize),
                                 _sendBuf(_config.windowSize) {}

  Result<void> write(std::span<const std::byte> buf) override;
  Result<size_t> readSome(std::span<std::byte> buf) override;

  Result<void> open();

  ~TouConnection() override;

private:
  Result<void> sendSegment(std::span<const std::byte> payload);
  Result<Packet> receivePacket(Duration timeout);
  Result<void> verifyPacket(const Packet &);
  Result<void> handlePacket(const Packet &);
  Result<void> sendAck(bool);
  Duration timeToDeadline() const;
  void updateDeadline();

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
