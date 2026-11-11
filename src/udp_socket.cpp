#include "udp_socket.hpp"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <system_error>

Result<void> UdpSocket::bind(Address localAddr) {
  if (_sockfd >= 0) {
    return std::unexpected(std::make_error_code(std::errc::already_connected));
  }
  double seconds = _timeout.count();
  if (!std::isfinite(seconds) || seconds <= 0 ||
      seconds >= std::chrono::duration<double>(std::chrono::microseconds::max()).count() ||
      localAddr.port > 65535) {
    return std::unexpected(std::make_error_code(std::errc::invalid_argument));
  }
  // Round up: a zero socket timeout would disable the timeout entirely.
  auto micros = std::chrono::ceil<std::chrono::microseconds>(_timeout).count();
  timeval timeout{};
  timeout.tv_sec = micros / 1000000;
  timeout.tv_usec = micros % 1000000;

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(localAddr.port);
  if (inet_pton(AF_INET, localAddr.ip.c_str(), &address.sin_addr) != 1) {
    return std::unexpected(std::make_error_code(std::errc::invalid_argument));
  }

  int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
  if (sockfd < 0) {
    return std::unexpected(std::error_code(errno, std::generic_category()));
  }
  if (setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0 ||
      ::bind(sockfd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) < 0) {
    auto error = std::error_code(errno, std::generic_category());
    close(sockfd);
    return std::unexpected(error);
  }
  _sockfd = sockfd;
  return {};
}

Result<void> UdpSocket::sendTo(Address to, std::span<const std::byte> msg) {
  if (to.port == 0 || to.port > 65535) {
    return std::unexpected(std::make_error_code(std::errc::invalid_argument));
  }
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(to.port);
  if (inet_pton(AF_INET, to.ip.c_str(), &address.sin_addr) != 1) {
    return std::unexpected(std::make_error_code(std::errc::invalid_argument));
  }
  ssize_t sent;
  do {
    sent = sendto(_sockfd, msg.data(), msg.size(), 0,
                  reinterpret_cast<const sockaddr *>(&address), sizeof(address));
  } while (sent < 0 && errno == EINTR);
  if (sent < 0) {
    return std::unexpected(std::error_code(errno, std::generic_category()));
  }
  if (static_cast<size_t>(sent) != msg.size()) {
    return std::unexpected(std::make_error_code(std::errc::message_size));
  }
  return {};
}

Result<size_t> UdpSocket::receiveSome(std::span<std::byte> buf) {
  if (buf.empty()) {
    return 0;
  }
  for (;;) {
    iovec buffer{buf.data(), buf.size()};
    msghdr message{};
    message.msg_iov = &buffer;
    message.msg_iovlen = 1;
    ssize_t received = recvmsg(_sockfd, &message, 0);
    if (received < 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        return std::unexpected(std::make_error_code(std::errc::timed_out));
      }
      return std::unexpected(std::make_error_code(static_cast<std::errc>(errno)));
    }
    if (message.msg_flags & MSG_TRUNC) {
      return std::unexpected(std::make_error_code(std::errc::message_size));
    }
    if (received > 0) {
      return static_cast<size_t>(received);
    }
  }
}

Result<size_t> UdpSocket::receive(std::span<std::byte> buf) {
  size_t total = 0;
  while (total < buf.size()) {
    auto received = receiveSome(buf.subspan(total));
    if (!received) {
      return std::unexpected(received.error());
    }
    total += *received;
  }
  return total;
}

UdpSocket::~UdpSocket() {
  if (_sockfd >= 0) {
    close(_sockfd);
  }
}
