/**
 * @file src/stream_policy.h
 * @brief Small decisions of a stream that depend only on time: encoding a still picture.
 */
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace stream_policy {
  using clock = std::chrono::steady_clock;

  /**
   * How long the encoder waits for a new picture before encoding the last one again: `active` (rate control
   * converging) until CONVERGE after the last new picture, then IDLE, a keep-alive for the client's stall detection.
   */
  class still_pacer_t {
  public:
    static constexpr std::chrono::milliseconds CONVERGE {500};
    static constexpr std::chrono::milliseconds IDLE {500};

    still_pacer_t(std::chrono::nanoseconds active, bool idles):
        active {active},
        idles {idles} {}

    void new_picture(clock::time_point now) {
      last_new = now;
    }

    std::chrono::nanoseconds wait(clock::time_point now) const {
      return idles && now - last_new >= CONVERGE ? std::max<std::chrono::nanoseconds>(active, IDLE) : active;
    }

  private:
    std::chrono::nanoseconds active;
    bool idles;
    clock::time_point last_new {};
  };
}  // namespace stream_policy
