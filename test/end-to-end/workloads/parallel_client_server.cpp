
#include "connection.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <print>
#include <random>
#include <string_view>
#include <vector>

int main(int argc, char **argv) {
  const auto parse = [](std::string_view text, auto &value) {
    const auto *end = text.data() + text.size();
    auto [ptr, err] = std::from_chars(text.data(), end, value);
    return err == std::errc{} && ptr == end;
  };
  uint16_t localPort, peerPort;
  size_t iterations, msgSize;
  uint32_t seed;
  if (argc != 6 || !parse(argv[1], localPort) || !localPort ||
      !parse(argv[2], peerPort) || !peerPort || localPort == peerPort ||
      !parse(argv[3], iterations) || !iterations ||
      !parse(argv[4], msgSize) || !msgSize || !parse(argv[5], seed)) {
    std::println(stderr,
                 "Usage: {} LOCAL_PORT PEER_PORT ITERATIONS MSG_SIZE SHARED_SEED",
                 argv[0]);
    return 2;
  }
  auto connection =
      Connection::make({"127.0.0.1", localPort}, {"127.0.0.1", peerPort});
  if (auto opened = connection->open(); !opened) {
    std::println(stderr, "open: {}", opened.error().message());
    return 1;
  }

  std::mt19937 gen(seed);
  std::uniform_int_distribution<unsigned short> dist(0, 255);
  std::vector<std::byte> msg(msgSize), reply(msgSize);
  for (size_t i = 0; i < iterations; ++i) {
    std::generate(msg.begin(), msg.end(),
                  [&] { return static_cast<std::byte>(dist(gen)); });
    if (auto written = connection->write(msg); !written) {
      std::println(stderr, "write at iteration {}: {}", i + 1, written.error().message());
      return 1;
    }
    if (auto received = connection->read(reply); !received) {
      std::println(stderr, "read at iteration {}: {}", i + 1, received.error().message());
      return 1;
    }
    if (reply != msg) {
      std::println(stderr, "Peer payload mismatch at iteration {}", i + 1);
      return 1;
    }
  }
  if (!connection->close()) {
    std::println(stderr, "Failed to close the connection");
    return 1;
  }
}
