#include "connection.hpp"

#include <charconv>
#include <cstdint>
#include <print>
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
  if (argc != 5 || !parse(argv[1], localPort) || !localPort ||
      !parse(argv[2], peerPort) || !peerPort || localPort == peerPort ||
      !parse(argv[3], iterations) || !iterations || !parse(argv[4], msgSize) || !msgSize) {
    std::println(stderr, "Usage: {} LOCAL_PORT PEER_PORT ITERATIONS MSG_SIZE", argv[0]);
    return 2;
  }
  auto connection = Connection::make({"127.0.0.1", localPort}, {"127.0.0.1", peerPort});
  if (auto opened = connection->open(); !opened) {
    std::println(stderr, "open: {}", opened.error().message());
    return 1;
  }

  std::vector<std::byte> msg(msgSize);
  for (size_t i = 0; i < iterations; ++i) {
    if (auto received = connection->read(msg); !received) {
      std::println(stderr, "read at iteration {}: {}", i + 1, received.error().message());
      return 1;
    }
    if (auto written = connection->write(msg); !written) {
      std::println(stderr, "write at iteration {}: {}", i + 1, written.error().message());
      return 1;
    }
  }
  if (!connection->close()) {
    std::println(stderr, "Failed to close the connection");
    return 1;
  }
}
