#pragma once

#include "connection.hpp"

#include <algorithm>
#include <iostream>
#include <memory>
#include <random>
#include <vector>

class EchoClient {
public:
  EchoClient(std::unique_ptr<Connection> connection, size_t iterations,
             size_t msgSize, size_t randomSeed)
      : _connection(std::move(connection)), _iterations(iterations),
        _msgSize(msgSize), gen(randomSeed) {}

  using Buffer = std::vector<std::byte>;

  Buffer generateMessage() {
    Buffer msg(_msgSize);
    std::uniform_int_distribution<unsigned short> dist(0, 255);
    std::generate(msg.begin(), msg.end(),
                  [this, &dist] { return static_cast<std::byte>(dist(gen)); });
    return msg;
  }

  bool run() {
    std::cerr << "client start" << std::endl;
    auto result = _connection->open();
    if (!result) {
      std::cerr << "connection fail" << std::endl;
      std::cerr << result.error() << std::endl;
      return false;
    }

    for (size_t i = 0; i < _iterations; ++i) {
      auto msg = generateMessage();
      if (!_connection->write(msg)) {
        return false;
      }

      Buffer result(_msgSize);
      if (!_connection->read(result) || result != msg) {
        return false;
      }
    }
    return true;
  }

private:
  std::unique_ptr<Connection> _connection;
  size_t _iterations;
  size_t _msgSize;
  std::mt19937 gen;
};
