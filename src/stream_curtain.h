/**
 * @file src/stream_curtain.h
 * @brief The curtain over a Steam library game's stream: nothing of Steam shows around the game.
 *
 * Host to client on the control stream, type `0x7A01`, whenever the state changes and once as a stream starts:
 * u8 version, u8 state (1 the picture is held back, 2 shown), u16 LE seconds after which a held-back picture is
 * shown whatever happens (0: no limit), then reserved bytes. A client's own launch screen can lift on "shown";
 * clients that do not know the message ignore it.
 */
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>

namespace stream_curtain {
  constexpr std::uint16_t message_type = 0x7A01;
  constexpr std::uint8_t version = 1;
  constexpr std::uint8_t held_back = 1;
  constexpr std::uint8_t shown = 2;

  constexpr std::array<std::uint8_t, 4> payload(bool hidden, std::uint16_t reveal_after_s) {
    return {version, hidden ? held_back : shown, static_cast<std::uint8_t>(reveal_after_s & 0xff), static_cast<std::uint8_t>(reveal_after_s >> 8)};
  }
}  // namespace stream_curtain

namespace steam_library {
  /**
   * Whether a game entry's stream is held back, so that nothing of Steam shows: until the game's window is in front
   * (the app Gamescope draws is neither none nor Steam, 769; its overlay over a game does not count), and again once
   * Steam is back in front after it. Never for ever: Steam is shown if no game window came within reveal_after of
   * the
   * first call or of watched_from, the client's first picture (the game still loads, Steam asks something, or this
   * missed the window; 0 waits for ever), and when
   * the player goes to Steam while the game's window is still there. Without the focus (no X connection) the game
   * running for a while counts.
   */
  class curtain_t {
  public:
    using clock = std::chrono::steady_clock;
    static constexpr std::uint32_t STEAM = 769;
    static constexpr std::chrono::seconds REVEAL_AFTER {7};
    static constexpr std::chrono::seconds STEAM_ON_PURPOSE {2};
    static constexpr std::chrono::seconds UNKNOWN_FOCUS_WAIT {3};

    explicit curtain_t(std::chrono::milliseconds reveal_after = REVEAL_AFTER):
        reveal_after {reveal_after} {}

    /// game_window: some app other than Steam still has a window; nothing when that is not known.
    bool hidden(std::optional<std::uint32_t> focused, bool game_running, clock::time_point now, std::optional<bool> game_window = std::nullopt) {
      if (!begun) {
        begun = now;
      }
      if (!game_running) {
        running_since.reset();
      } else if (!running_since) {
        running_since = now;
      }
      const bool game_front = focused ? *focused != 0 && *focused != STEAM :
                                        running_since && now - *running_since >= UNKNOWN_FOCUS_WAIT;
      if (game_front) {
        seen = true;
        steam_since.reset();
        return false;
      }
      if (!seen) {
        timed_out = reveal_after.count() > 0 && now - *begun >= reveal_after;
        return !timed_out;
      }
      if (!game_running) {
        return true;  // the game quit: nothing of Steam until the session ends
      }
      if (game_window) {
        // Steam in front with the game's window still there: the player went to Steam (its settings from the
        // overlay, the library), shown at once. Without the window the game is on its way out.
        return !*game_window;
      }
      if (!steam_since) {
        steam_since = now;
      }
      return now - *steam_since < STEAM_ON_PURPOSE;
    }

    /// The time allowed counts from now: a client has just started showing the stream.
    void watched_from(clock::time_point now) {
      begun = now;
    }

    /// The last answer showed Steam because no game window came in time.
    bool gave_up() const {
      return timed_out && !seen;
    }

  private:
    std::chrono::milliseconds reveal_after;
    std::optional<clock::time_point> begun;
    std::optional<clock::time_point> running_since;
    std::optional<clock::time_point> steam_since;
    bool seen {};
    bool timed_out {};
  };
}  // namespace steam_library
