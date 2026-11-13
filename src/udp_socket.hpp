#pragma once

#include "common.hpp"

#include <cstddef>
#include <span>

// A RAII wrapper over a unix UDP socket
class UdpSocket {
public:
  UdpSocket() = default;
  Result<void> bind(Address localAddr);

  Result<void> sendTo(Address to, std::span<const std::byte> msg);
  // Finite, nonnegative wait budget; zero checks without waiting.
  Result<size_t> receiveSome(std::span<std::byte> buf, Duration timeout);

  ~UdpSocket();

  UdpSocket(const UdpSocket &) = delete;
  UdpSocket &operator=(const UdpSocket &) = delete;

private:
  int _sockfd = -1;
};
