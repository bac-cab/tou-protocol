#pragma once

#include "connection.hpp"
#include "protocol.hpp"
#include "udp_socket.hpp"

namespace tou {

// Tou (Tcp-Over-Udp)
class TouConnection : public IConnection {
public:
  TouConnection(Config config) : _config(std::move(config)),
                                 _udpSocket(_config.timeout) {}

  Result<void> write(std::span<const std::byte> buf) override;
  Result<size_t> readSome(std::span<std::byte> buf) override;

  Result<void> open();

  ~TouConnection() override;

private:
  Result<void> sendSegment(std::span<const std::byte> payload);
  Result<Packet> receivePacket();
  Result<void> verifyPacket(const Packet &);
  Result<void> handlePacket(const Packet &);

  size_t _ackNum{0};
  size_t _seqNum{0};
  size_t _lastSent{0};
  Config _config{};
  UdpSocket _udpSocket;
};

} // namespace tou
