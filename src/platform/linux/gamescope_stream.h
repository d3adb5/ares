/**
 * @file src/platform/linux/gamescope_stream.h
 * @brief Frames and input for a Gamescope running `--backend ares`, with no virtual display.
 */
#pragma once

#include "gamescope_focus.h"
#include "src/client_hdr.h"
#include "src/platform/common.h"
#include "src/stream_curtain.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace video {
  struct config_t;
}

namespace platf::gamescope_stream {

  /**
   * One Gamescope's socket. It serves one connection, so capture and input share
   * it: capture connects, and input follows whichever connection is current.
   */
  class session_t {
  public:
    /** Make fd the connection in use; it stays the caller's to close. */
    void attach(int fd);
    /** Forget fd, unless a newer connection has taken over. */
    void detach(int fd);
    /** Send one message. False when nothing is connected or the send failed. */
    bool send(const void *message, std::size_t size);
    /** The display of the client streaming it, for Gamescope's HDR metadata and EDID. */
    void set_client_display(const client_hdr::display_t &display);
    client_hdr::display_t client_display();
    /**
     * The curtain over a Steam library game (steam_library::curtain_t): while hidden, Gamescope's frames are not
     * passed on and the client gets one blank picture. draw_curtain starts one for a launch; the capture asks
     * curtain_hides for every frame, so the picture changes with the frame Gamescope's focus changed on.
     */
    void draw_curtain(std::chrono::milliseconds reveal_after, std::string name);
    /** No curtain: everything is shown (hide false), or nothing until the next launch (a Steam kept warm). */
    void set_hidden(bool hide);
    /** What the launch's watch knows: whether the game runs, and the DISPLAY Gamescope's focus is read from. */
    void curtain_game(bool running, const std::string &x_display);
    /** A client was just told its picture is held back: the curtain's time limit counts from here. */
    void curtain_watched();
    /** Capture thread, per frame of a client's stream: whether this frame is held back. */
    bool curtain_hides(std::chrono::steady_clock::time_point now);
    bool hidden() const {
      return hidden_now.load();
    }
    /** Seconds after which a drawn curtain shows the stream whatever happens; 0 without one or without a limit. */
    int curtain_reveal_after() const {
      return reveal_after_s.load();
    }
    /** What runs when Steam gives the game its input back (ARES_STATE_GAME_INPUT_HELD clears); one per owner. */
    void on_input_returned(const void *owner, std::function<void()> listener);
    /** Drop owner's listener, unless another owner's has replaced it. */
    void forget_input_returned(const void *owner);
    void input_returned();

  private:
    std::mutex listener_mutex;  ///< Held while the listener runs, so forgetting it waits.
    const void *listener_owner {nullptr};
    std::function<void()> listener;
    std::mutex mutex;
    int fd {-1};
    client_hdr::display_t display;
    std::atomic_bool hidden_now {false};
    std::atomic_int reveal_after_s {0};
    std::mutex curtain_mutex;
    std::optional<steam_library::curtain_t> curtain;  ///< None: hidden_now is as set_hidden left it.
    gamescope::focus_reader_t focus;
    std::string curtain_name;  ///< For the log.
    std::string x_display;
    bool game_running {false};
  };

  /** The session of a socket path, created on first use. */
  std::shared_ptr<session_t> session_for(const std::string &socket);

  /** The session of a socket path if it has one; null otherwise. */
  std::shared_ptr<session_t> find_session(const std::string &socket);

  /** Drop what is kept for a socket, once its Gamescope is gone. */
  void forget_session(const std::string &socket);

  /** Capture from config.gamescope_stream_socket; null when it cannot connect. */
  std::shared_ptr<display_t> display(mem_type_e memory, const video::config_t &config);

}  // namespace platf::gamescope_stream
