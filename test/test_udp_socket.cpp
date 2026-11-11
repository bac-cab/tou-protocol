#include "udp_socket.hpp"

#include <array>
#include <cassert>
#include <limits>
#include <system_error>

int main() {
  for (float seconds : {0.0f, -1.0f, std::numeric_limits<float>::infinity(),
                        std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::max()}) {
    UdpSocket invalidTimeout{Duration{seconds}};
    auto result = invalidTimeout.bind({"127.0.0.1", 0});
    assert(!result && result.error() == std::errc::invalid_argument);
  }

  UdpSocket socket{std::chrono::milliseconds{20}};
  auto invalid = socket.bind({"invalid", 0});
  assert(!invalid && invalid.error() == std::errc::invalid_argument);
  assert(socket.bind({"127.0.0.1", 0})); // Failure did not consume the socket.
  auto duplicate = socket.bind({"127.0.0.1", 0});
  assert(!duplicate && duplicate.error() == std::errc::already_connected);

  assert(socket.receiveSome({}) == 0);
  std::array<std::byte, 1> buffer{};
  auto start = std::chrono::steady_clock::now();
  auto received = socket.receiveSome(buffer);
  assert(!received && received.error() == std::errc::timed_out);
  assert(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds{20});
  auto fullReceive = socket.receive(buffer);
  assert(!fullReceive && fullReceive.error() == std::errc::timed_out);

  auto invalidDestination = socket.sendTo({"invalid", 12345}, {});
  assert(!invalidDestination && invalidDestination.error() == std::errc::invalid_argument);
  assert(socket.sendTo({"127.0.0.1", 12345}, {}));
}
