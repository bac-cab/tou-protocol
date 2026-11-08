#pragma once

#include <span>

class IConnection {
public:
  virtual bool write(std::span<const std::byte> payload) = 0;
  virtual size_t readSome(std::span<std::byte> buf) = 0;
  virtual bool read(std::span<std::byte> buf) {
    while (!buf.empty()) {
      size_t received = readSome(buf);
      buf = buf.subspan(received);
    }
    return true;
  }
  virtual ~IConnection() = 0;
};
