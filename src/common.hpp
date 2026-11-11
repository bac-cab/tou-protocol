#pragma once

#include <chrono>
#include <expected>
#include <string>
#include <system_error>

template <typename ResultTy>
using Result = std::expected<ResultTy, std::error_code>;

using Duration = std::chrono::duration<float>;

struct Address {
  std::string ip;
  size_t port;
};
