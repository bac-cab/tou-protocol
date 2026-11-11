#pragma once

#include "common.hpp"

#include <cstddef>
#include <span>

// A RAII wrapper over a unix UDP socket
class UdpSocket {
public:
  // Timeout must be finite and positive; bind() validates it.
  UdpSocket(Duration timeout) : _timeout(timeout) {}
  Result<void> bind(Address localAddr);

  Result<void> sendTo(Address to, std::span<const std::byte> msg);
  // shortcut: timeout applies per recvmsg call; use a deadline for a total operation limit.
  Result<size_t> receiveSome(std::span<std::byte> buf);
  Result<size_t> receive(std::span<std::byte> buf);

  ~UdpSocket();

  UdpSocket(const UdpSocket &) = delete;
  UdpSocket &operator=(const UdpSocket &) = delete;

private:
  Duration _timeout;
  int _sockfd = -1;
};
