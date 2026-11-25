#include "udp_socket.hpp"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cassert>
#include <limits>
#include <system_error>

int main() {
  UdpSocket socket;
  auto invalidPort = socket.bind({"127.0.0.1", 65536});
  assert(!invalidPort && invalidPort.error() == std::errc::invalid_argument);
  auto invalid = socket.bind({"invalid", 0});
  assert(!invalid && invalid.error() == std::errc::invalid_argument);
  assert(socket.bind({"127.0.0.1", 0})); // Failure did not consume the socket.
  auto duplicate = socket.bind({"127.0.0.1", 0});
  assert(!duplicate && duplicate.error() == std::errc::already_connected);

  assert(socket.receiveSome({}, Duration::zero()) == 0);
  std::array<std::byte, 1> buffer{};
  for (float seconds : {-1.0f, std::numeric_limits<float>::infinity(),
                        std::numeric_limits<float>::quiet_NaN()}) {
    auto invalidTimeout = socket.receiveSome(buffer, Duration{seconds});
    assert(!invalidTimeout && invalidTimeout.error() == std::errc::invalid_argument);
  }
  UdpSocket unbound;
  auto invalidSocket = unbound.receiveSome(buffer, Duration::zero());
  assert(!invalidSocket && invalidSocket.error() == std::errc::bad_file_descriptor);

  auto immediate = socket.receiveSome(buffer, Duration::zero());
  assert(!immediate && immediate.error() == std::errc::timed_out);
  for (auto timeout : {std::chrono::milliseconds{20}, std::chrono::milliseconds{40}}) {
    auto start = std::chrono::steady_clock::now();
    auto received = socket.receiveSome(buffer, timeout);
    assert(!received && received.error() == std::errc::timed_out);
    assert(std::chrono::steady_clock::now() - start >= timeout);
  }

  auto invalidDestination = socket.sendTo({"invalid", 12345}, {});
  assert(!invalidDestination && invalidDestination.error() == std::errc::invalid_argument);
  for (size_t port : {size_t{0}, size_t{65536}}) {
    auto invalid = socket.sendTo({"127.0.0.1", port}, {});
    assert(!invalid && invalid.error() == std::errc::invalid_argument);
  }

  int peer = ::socket(AF_INET, SOCK_DGRAM, 0);
  assert(peer >= 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  assert(::bind(peer, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
  socklen_t length = sizeof(address);
  assert(getsockname(peer, reinterpret_cast<sockaddr *>(&address), &length) == 0);
  const Address peerAddress{"127.0.0.1", ntohs(address.sin_port)};
  UdpSocket occupied;
  assert(!occupied.bind(peerAddress));

  const std::array payload{std::byte{1}, std::byte{0}, std::byte{255}};
  assert(socket.sendTo(peerAddress, payload));
  std::array<std::byte, 3> sent{};
  assert(recv(peer, sent.data(), sent.size(), MSG_DONTWAIT) == 3);
  assert(sent == payload);

  assert(socket.sendTo({"127.0.0.1", ntohs(address.sin_port)}, {}));
  // Discover the wrapper's ephemeral address without adding a public socket accessor.
  assert(recvfrom(peer, buffer.data(), buffer.size(), MSG_DONTWAIT,
                  reinterpret_cast<sockaddr *>(&address), &length) == 0);
  buffer[0] = std::byte{42};
  for (auto timeout : {Duration::zero(), Duration{std::numeric_limits<float>::max()}}) {
    assert(sendto(peer, buffer.data(), buffer.size(), 0,
                  reinterpret_cast<const sockaddr *>(&address), length) == 1);
    buffer[0] = std::byte{};
    auto received = socket.receiveSome(buffer, timeout);
    assert(received && *received == 1 && buffer[0] == std::byte{42});
  }
  std::array<std::byte, 2> oversized{};
  assert(sendto(peer, oversized.data(), oversized.size(), 0,
                reinterpret_cast<const sockaddr *>(&address), length) == 2);
  auto truncated = socket.receiveSome(buffer, Duration::zero());
  assert(!truncated && truncated.error() == std::errc::message_size);
  close(peer);
  {
    UdpSocket rebound;
    assert(rebound.bind(peerAddress));
  }
  // Destruction releases the port.
  UdpSocket rebound;
  assert(rebound.bind(peerAddress));
}
