#include "udp_socket.hpp"

#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <limits>
#include <system_error>

Result<void> UdpSocket::bind(Address localAddr) {
  if (_sockfd >= 0) {
    return std::unexpected(std::make_error_code(std::errc::already_connected));
  }
  if (localAddr.port > 65535) {
    return std::unexpected(std::make_error_code(std::errc::invalid_argument));
  }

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
  if (::bind(sockfd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) < 0) {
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

Result<size_t> UdpSocket::receiveSome(std::span<std::byte> buf, Duration timeout) {
  if (!std::isfinite(timeout.count()) || timeout < Duration::zero()) {
    return std::unexpected(std::make_error_code(std::errc::invalid_argument));
  }
  if (buf.empty()) {
    return 0;
  }
  if (_sockfd < 0) {
    return std::unexpected(std::make_error_code(std::errc::bad_file_descriptor));
  }

  auto start = std::chrono::steady_clock::now();
  bool firstAttempt = true;
  for (;;) {
    auto remaining = std::chrono::duration<double>(timeout) - (std::chrono::steady_clock::now() - start);
    if (!firstAttempt && remaining.count() <= 0) {
      return std::unexpected(std::make_error_code(std::errc::timed_out));
    }
    firstAttempt = false;
    double milliseconds = std::ceil(std::chrono::duration<double, std::milli>(remaining).count());
    // Clamp long waits to poll's range; zero still makes one nonblocking attempt.
    int wait = milliseconds <= 0 ? 0 :
               milliseconds >= std::numeric_limits<int>::max() ? std::numeric_limits<int>::max() :
               static_cast<int>(milliseconds);
    pollfd socket{_sockfd, POLLIN, 0};
    int ready = poll(&socket, 1, wait);
    if (ready < 0) {
      if (errno == EINTR) {
        continue;
      }
      return std::unexpected(std::error_code(errno, std::generic_category()));
    }
    if (ready == 0) {
      continue;
    }
    if (socket.revents & POLLNVAL) {
      return std::unexpected(std::make_error_code(std::errc::bad_file_descriptor));
    }

    iovec buffer{buf.data(), buf.size()};
    msghdr message{};
    message.msg_iov = &buffer;
    message.msg_iovlen = 1;
    ssize_t received = recvmsg(_sockfd, &message, MSG_DONTWAIT);
    if (received < 0) {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
        continue;
      }
      return std::unexpected(std::error_code(errno, std::generic_category()));
    }
    if (message.msg_flags & MSG_TRUNC) {
      return std::unexpected(std::make_error_code(std::errc::message_size));
    }
    if (received > 0) {
      return static_cast<size_t>(received);
    }
  }
}

UdpSocket::~UdpSocket() {
  if (_sockfd >= 0) {
    close(_sockfd);
  }
}
