/**
 * @file src/socket_wait.h
 * @brief Sleeping until a non-blocking socket has something to read.
 */
#pragma once

#include <chrono>
#include <poll.h>

namespace socket_wait {
  /// Sleeps until `fd` has a datagram or a pending error, or `timeout` passes (also ends early on a signal).
  inline void readable(int fd, std::chrono::milliseconds timeout) {
    pollfd entry {fd, POLLIN, 0};
    ::poll(&entry, 1, static_cast<int>(timeout.count()));
  }
}  // namespace socket_wait
