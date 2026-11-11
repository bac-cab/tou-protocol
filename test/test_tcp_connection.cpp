#include "tcp_connection.hpp"

#include <future>
#include <memory>
#include <stdexcept>
#include <vector>

int main() {
  auto server =
      std::make_unique<TcpConnection>("127.0.0.1", 25003, "127.0.0.1", 25002);
  // Empty operations must not wait for a peer.
  server->write({});
  if (server->readSome({}) != 0) {
    throw std::runtime_error("Empty read returned data");
  }

  TcpConnection client("127.0.0.1", 25002, "127.0.0.1", 25003);
  constexpr size_t size = 1024 * 1024;
  auto result = std::async(std::launch::async,
                           [server = std::move(server)] {
    const std::byte greeting{42};
    server->write(std::span(&greeting, 1));
    std::vector<std::byte> message(size);
    server->read(message);
    server->write(message);
    // Destruction closes the socket after the echo.
  });

  // Either peer can send first; neither constructor waits for a connection.
  std::byte greeting{};
  client.read(std::span(&greeting, 1));
  if (greeting != std::byte{42}) {
    throw std::runtime_error("Server-first message mismatch");
  }
  std::vector<std::byte> message(size);
  for (size_t i = 0; i < size; ++i) {
    message[i] = static_cast<std::byte>(i % 251);
  }
  client.write(message);
  std::vector<std::byte> echo(size);
  client.read(echo);
  if (echo != message) {
    throw std::runtime_error("Large echo mismatch");
  }
  result.get();

  try {
    client.read(std::span<std::byte>(echo).first(1));
  } catch (const boost::system::system_error &error) {
    if (error.code() == boost::asio::error::eof) {
      return 0;
    }
    throw;
  }
  throw std::runtime_error("Peer disconnect was not reported");
}
