#pragma once

#ifdef TOU_DEBUG_TRACE

#include "packet.hpp"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <syncstream>

namespace tou {

// peer is the configured destination; the socket does not report the sender.
inline void tracePacket(const Address &local, const Address &peer,
                        const char *direction, const Packet *packet,
                        size_t bytes, std::error_code error = {}) {
  static const auto start = std::chrono::steady_clock::now();
  const auto elapsed = std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now() - start).count();
  std::osyncstream out(std::clog);
  out << "[tou] +" << std::fixed << std::setprecision(3) << elapsed
      << "ms local=" << local.ip << ':' << local.port
      << " peer=" << peer.ip << ':' << peer.port << ' ' << direction
      << " bytes=" << bytes;
  if (packet) {
    out << " syn=" << packet->syn << " ack=" << packet->ack
        << " seq=" << packet->seqNum << " ackNum=" << packet->ackNum
        << " payload=" << packet->payload.size() << " hex=";
    for (auto byte : packet->payload) {
      out << std::hex << std::setfill('0') << std::setw(2)
          << std::to_integer<unsigned int>(byte);
    }
    out << std::dec;
  }
  if (error) {
    out << " result=" << (error == std::errc::timed_out ? "timeout" : "error")
        << " error=" << error.message();
  } else {
    out << " result=ok";
  }
  out << '\n';
}

} // namespace tou

#endif
