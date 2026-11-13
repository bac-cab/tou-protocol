#pragma once

#include "connection.hpp"

#include <memory>
#include <vector>

class EchoServer {
public:
  EchoServer(std::unique_ptr<Connection> connection, size_t iterations,
             size_t msgSize)
      : _connection(std::move(connection)), _iterations(iterations),
        _msgSize(msgSize) {}

  using Buffer = std::vector<std::byte>;

  bool run() {
    if (!_connection->open()) {
      return false;
    }

    for (size_t i = 0; i < _iterations; ++i) {
      Buffer msg(_msgSize);
      if (!_connection->read(msg) || !_connection->write(msg)) {
        return false;
      }
    }
    return true;
  }

private:
  std::unique_ptr<Connection> _connection;
  size_t _iterations;
  size_t _msgSize;
};
