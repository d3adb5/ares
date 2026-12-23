/**
 * @file src/stream_pause.h
 * @brief Ares' stream pause: a client that shows nothing (in the background) asks for no video and audio.
 *
 * Advertised in DESCRIBE as `a=x-ares-general.streamPause:1`; clients that never send the message are unaffected.
 * Message (client to host, control stream): u8 version, u8 state (0 streaming, 1 paused), u16 LE keepalive in
 * seconds (0: the client keeps its usual pings), then reserved bytes.
 */
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace stream_pause {
  constexpr std::uint16_t message_type = 0x7A00;
  constexpr int version = 1;
  constexpr std::string_view sdp_attribute = "x-ares-general.streamPause";

  /// The longest a paused client may stay quiet: the host notices a vanished client within this.
  constexpr std::chrono::seconds longest_window {120};

  struct request_t {
    bool paused;
    std::chrono::seconds keepalive;
  };

  /// The request in a message's payload; nullopt for a malformed one or an unknown state.
  inline std::optional<request_t> parse(std::string_view payload) {
    if (payload.size() < 4 || static_cast<std::uint8_t>(payload[0]) < 1) {
      return std::nullopt;
    }
    const auto state = static_cast<std::uint8_t>(payload[1]);
    if (state > 1) {
      return std::nullopt;
    }
    const auto keepalive = static_cast<std::uint16_t>(static_cast<std::uint8_t>(payload[2]) |
                                                      static_cast<std::uint8_t>(payload[3]) << 8);
    return request_t {state == 1, std::chrono::seconds {keepalive}};
  }

  /// What a session's pause looks like to the threads that act on it.
  struct state_t {
    std::atomic_bool paused {false};
    std::atomic<std::int64_t> keepalive_s {0};

    void apply(const request_t &request) {
      keepalive_s.store(request.keepalive.count(), std::memory_order_relaxed);
      paused.store(request.paused, std::memory_order_release);
    }

    bool on() const {
      return paused.load(std::memory_order_acquire);
    }

    /// How long the client may stay quiet: three of its keepalives while paused, never below the usual timeout.
    std::chrono::milliseconds ping_timeout(std::chrono::milliseconds usual) const {
      const std::chrono::seconds keepalive {keepalive_s.load(std::memory_order_relaxed)};
      if (!on() || keepalive.count() <= 0) {
        return usual;
      }
      const std::chrono::milliseconds window = std::min<std::chrono::milliseconds>(keepalive * 3, longest_window);
      return std::max(usual, window);
    }

    /// Whether to release what a silent client holds (client_link_monitor_t). A paused one is silent by design.
    [[nodiscard]] bool should_release_input(auto &link, auto now, auto listening_since) const {
      return !on() && link.should_release_input(now, listening_since);
    }
  };
}  // namespace stream_pause
