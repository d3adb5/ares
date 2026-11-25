/**
 * @file src/steam_keeper_backoff.h
 * @brief How long the Steam keeper waits after a kept Steam exits before starting it again.
 */
#pragma once

#include <algorithm>
#include <chrono>

namespace proc {

  /**
   * A kept Steam that exits is started again after AFTER_EXIT. One that exits within QUICK of its start (it handed
   * itself to another Steam of the user, or fails at once) doubles the wait each time, up to MAX; one that lived
   * QUICK or longer resets it.
   */
  class steam_keeper_backoff_t {
  public:
    static constexpr std::chrono::seconds AFTER_EXIT {5};
    static constexpr std::chrono::seconds QUICK {60};
    static constexpr std::chrono::seconds MAX {600};

    struct wait_t {
      std::chrono::seconds delay;
      bool backing_off;  ///< True only for the first exit that waits longer than AFTER_EXIT: log it once.
    };

    wait_t after_exit(std::chrono::steady_clock::duration lived) {
      if (lived >= QUICK) {
        delay = AFTER_EXIT;
        quick = false;
        return {delay, false};
      }
      const bool first = delay == AFTER_EXIT && quick;
      if (quick) {
        delay = std::min(delay * 2, MAX);
      }
      quick = true;
      return {delay, first};
    }

  private:
    std::chrono::seconds delay {AFTER_EXIT};
    bool quick {false};  ///< The last exit was a quick one.
  };

}  // namespace proc
