#pragma once

#include "common.hpp"

#include <cstddef>
#include <span>

class IConnection {
public:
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
  IConnection() = default;
  IConnection(const IConnection &) = delete;
  IConnection &operator=(const IConnection &) = delete;
  IConnection(IConnection &&) = delete;
  IConnection &operator=(IConnection &&) = delete;

  virtual ~IConnection() = default;
};
