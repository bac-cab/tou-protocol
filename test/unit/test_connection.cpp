#include "connection.hpp"

#include <array>
#include <cassert>

// Exercise the shared read loop without sockets or protocol state.
class ChunkedConnection : public Connection {
public:
  Result<void> open() override { return {}; }
  Result<void> write(std::span<const std::byte>) override { return {}; }
  Result<size_t> readSome(std::span<std::byte> buf) override {
    ++calls;
    if (fail) {
      return std::unexpected(std::make_error_code(std::errc::timed_out));
    }
    buf.front() = std::byte(calls);
    return 1;
  }

  size_t calls = 0;
  bool fail = false;
};

int main() {
  ChunkedConnection connection;
  assert(connection.read({}));
  assert(connection.calls == 0);

  std::array<std::byte, 3> buffer{};
  assert(connection.read(buffer));
  assert(connection.calls == 3);
  const std::array expected{std::byte{1}, std::byte{2}, std::byte{3}};
  assert(buffer == expected);

  connection.fail = true;
  auto result = connection.read(buffer);
  assert(!result && result.error() == std::errc::timed_out);
  assert(connection.calls == 4);
}
