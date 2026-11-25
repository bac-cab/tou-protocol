#pragma once

#include "common.hpp"

#include <memory>
#include <span>

class Connection {
public:
  static std::unique_ptr<Connection> make(Address source, Address dest);

  virtual Result<void> open() = 0;
  virtual Result<void> close() = 0;
  virtual Result<void> write(std::span<const std::byte> buf) = 0;
  virtual Result<size_t> readSome(std::span<std::byte> buf) = 0;
  virtual Result<void> read(std::span<std::byte> buf) {
    while (!buf.empty()) {
      auto received = readSome(buf);
      if (received) {
        buf = buf.subspan(*received);
      } else {
        return std::unexpected(received.error());
      }
    }
    return {};
  }
  Connection() = default;
  Connection(const Connection &) = delete;
  Connection &operator=(const Connection &) = delete;
  Connection(Connection &&) = delete;
  Connection &operator=(Connection &&) = delete;

  virtual ~Connection() = default;
};
