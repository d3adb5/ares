/**
 * @file src/platform/linux/stream_progress.h
 * @brief Which Gamescope stream frame an encoder last went on to, shared by capture and the encoder.
 */
#pragma once

#include <atomic>
#include <cstdint>
#include <sys/eventfd.h>
#include <unistd.h>

namespace platf {
  /**
   * The stream frame the encoder last started on. Gamescope's stream lends its
   * dma-bufs to capture, which hands one back once the encoder has moved past
   * it. VA-API and NVENC both report here. With events, wake is an eventfd
   * written whenever that moves.
   */
  struct stream_progress_t {
    explicit stream_progress_t(bool events):
        wake {events ? eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC) : -1} {
    }

    ~stream_progress_t() {
      if (wake >= 0) {
        close(wake);
      }
    }

    stream_progress_t(const stream_progress_t &) = delete;
    stream_progress_t &operator=(const stream_progress_t &) = delete;

    std::uint64_t load() const {
      return sequence.load();
    }

    void store(std::uint64_t value) {
      sequence.store(value);
      if (wake >= 0) {
        const std::uint64_t one = 1;
        (void) !write(wake, &one, sizeof(one));
      }
    }

    std::atomic_uint64_t sequence {0};
    int wake {-1};
  };
}  // namespace platf
