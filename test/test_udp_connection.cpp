#include "udp_connection.hpp"

#include <array>
#include <cassert>

int main() {
  using Connection = UdpConnection<1024>;
  const Address remote{"127.0.0.1", 25005};

  assert(!Connection::makeUdpConnection({"invalid", 0}, remote));
  assert(!Connection::makeUdpConnection({"127.0.0.1", 65536}, remote));
  assert(!Connection::makeUdpConnection({"127.0.0.1", 0}, {"invalid", 25005}));
  assert(!Connection::makeUdpConnection({"127.0.0.1", 0}, {"127.0.0.1", 65536}));
  assert(!Connection::makeUdpConnection({"127.0.0.1", 0}, {"127.0.0.1", 0}));

  // Reserve an ephemeral port to check bind failures without a fixed test port.
  int reserved = socket(AF_INET, SOCK_DGRAM, 0);
  assert(reserved >= 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int status = bind(reserved, reinterpret_cast<sockaddr *>(&address), sizeof(address));
  assert(status == 0);
  socklen_t length = sizeof(address);
  status = getsockname(reserved, reinterpret_cast<sockaddr *>(&address), &length);
  assert(status == 0);
  const Address local{"127.0.0.1", ntohs(address.sin_port)};
  assert(!Connection::makeUdpConnection(local, remote));
  close(reserved);

  auto connection = Connection::makeUdpConnection(local, remote);
  assert(connection);
  assert(!Connection::makeUdpConnection(local, remote));
  connection.reset();
  connection = Connection::makeUdpConnection(local, remote);
  assert(connection); // Destruction released the bound port.
  connection.reset();

  int peer = socket(AF_INET, SOCK_DGRAM, 0);
  assert(peer >= 0);
  address.sin_port = 0;
  status = bind(peer, reinterpret_cast<sockaddr *>(&address), sizeof(address));
  assert(status == 0);
  status = getsockname(peer, reinterpret_cast<sockaddr *>(&address), &length);
  assert(status == 0);
  connection = Connection::makeUdpConnection(local, {"127.0.0.1", ntohs(address.sin_port)});
  assert(connection);

  const std::array<std::byte, 5> payload{
      std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}};
  assert(connection->write(payload));
  std::array<std::byte, 5> received{};
  timeval timeout{1, 0};
  status = setsockopt(peer, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  assert(status == 0);
  assert(recv(peer, received.data(), received.size(), 0) == 5);
  assert(received == payload);

  address.sin_port = htons(local.port);
  auto sendToConnection = [&](std::span<const std::byte> bytes) {
    auto sent = sendto(peer, bytes.data(), bytes.size(), 0,
                       reinterpret_cast<sockaddr *>(&address), sizeof(address));
    assert(sent >= 0 && static_cast<size_t>(sent) == bytes.size());
  };
  assert(connection->readSome({}) == 0);
  sendToConnection({});
  sendToConnection(payload);
  assert(connection->readSome(received) == payload.size());
  assert(received == payload);

  sendToConnection(payload);
  bool smallBuffer = false;
  try {
    connection->readSome(std::span(received).first(2));
  } catch (const std::length_error &) {
    smallBuffer = true;
  }
  assert(smallBuffer);
  // The truncated datagram is consumed, not retained for the next read.
  sendToConnection(payload);
  assert(connection->readSome(received) == payload.size());
  assert(received == payload);

  received.fill(std::byte{});
  sendToConnection(std::span(payload).first(2));
  sendToConnection(std::span(payload).subspan(2));
  assert(connection->read(received));
  assert(received == payload);

  std::array<std::byte, 1025> oversized{};
  assert(!connection->write(oversized));
  sendToConnection(oversized);
  bool truncated = false;
  try {
    connection->readSome(oversized);
  } catch (const std::length_error &) {
    truncated = true;
  }
  assert(truncated);
  sendToConnection(payload);
  assert(connection->read(received));
  assert(received == payload);
  close(peer);
}
