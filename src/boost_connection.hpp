#pragma once

#include "connection.hpp"

#include <boost/asio.hpp>

#include <string>

class TcpConnection : public Connection {
public:
  TcpConnection(const std::string &localAddress, unsigned short localPort,
                const std::string &remoteAddress, unsigned short remotePort)
      : _remote(boost::asio::ip::make_address(remoteAddress), remotePort),
        _acceptor(_context, {boost::asio::ip::make_address(localAddress),
                             localPort}) {}

  Result<void> write(std::span<const std::byte> payload) override {
    if (!payload.empty()) {
      if (!_outgoing.is_open()) {
        _outgoing.connect(_remote);
      }
      boost::asio::write(_outgoing,
                         boost::asio::buffer(payload.data(), payload.size()));
    }
    return {};
  }

  Result<size_t> readSome(std::span<std::byte> buf) override {
    if (buf.empty()) {
      return 0;
    }
    if (!_incoming.is_open()) {
      _acceptor.accept(_incoming);
      _acceptor.close();
    }
    // EOF throws, preventing IConnection::read from looping without progress.
    return _incoming.read_some(boost::asio::buffer(buf.data(), buf.size()));
  }

private:
  using Tcp = boost::asio::ip::tcp;

  // shortcut: blocking, single-peer connections; add deadlines for production use.
  boost::asio::io_context _context;
  Tcp::endpoint _remote;
  Tcp::socket _incoming{_context};
  Tcp::socket _outgoing{_context};
  Tcp::acceptor _acceptor;
};
