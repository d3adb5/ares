/**
 * @file tests/unit/platform/test_gamescope_stream_curtain.cpp
 * @brief The curtain lifting over a still picture, against a fake Gamescope socket. Needs a VA-API GPU.
 */
#include "../../tests_common.h"

#include <atomic>
#include <drm_fourcc.h>
#include <filesystem>
#include <poll.h>
#include <src/config.h>
#include <src/platform/linux/ares_stream_v1.h>
#include <src/platform/linux/gamescope_stream.h>
#include <src/video.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
  using namespace std::literals;
  using clock_type = std::chrono::steady_clock;

  /** Greets, sends a pool, and one frame per request until the capture's first one is answered; then nothing. */
  class fake_gamescope_t {
  public:
    fake_gamescope_t():
        path {(std::filesystem::temp_directory_path() / ("ares-curtain-" + std::to_string(::getpid()))).string()} {
      ::unlink(path.c_str());
      sockaddr_un address {};
      address.sun_family = AF_UNIX;
      path.copy(address.sun_path, sizeof(address.sun_path) - 1);
      listener = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
      EXPECT_EQ(::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)), 0);
      EXPECT_EQ(::listen(listener, 1), 0);
      server = std::thread {[this] {
        serve();
      }};
    }

    ~fake_gamescope_t() {
      stop = true;
      server.join();
      ::close(listener);
      ::unlink(path.c_str());
    }

    /** Requests after the one capture starts with, which the only captured frame answers. */
    std::vector<clock_type::time_point> late_requests() {
      std::lock_guard lock {mutex};
      return {requests.begin() + std::min<std::size_t>(requests.size(), 1), requests.end()};
    }

    std::string path;

  private:
    template<typename T>
    static void send(int peer, T message, std::uint16_t type, int fd = -1) {
      message.hdr.type = type;
      message.hdr.size = sizeof(T);
      iovec io {&message, sizeof(T)};
      std::array<char, CMSG_SPACE(sizeof(int))> control {};
      msghdr header {};
      header.msg_iov = &io;
      header.msg_iovlen = 1;
      if (fd >= 0) {
        header.msg_control = control.data();
        header.msg_controllen = control.size();
        auto *rights = CMSG_FIRSTHDR(&header);
        rights->cmsg_level = SOL_SOCKET;
        rights->cmsg_type = SCM_RIGHTS;
        rights->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(rights), &fd, sizeof(int));
      }
      ::sendmsg(peer, &header, MSG_NOSIGNAL);
    }

    bool readable(int fd) {
      while (!stop) {
        pollfd entry {fd, POLLIN, 0};
        if (::poll(&entry, 1, 20) > 0) {
          return true;
        }
      }
      return false;
    }

    void serve() {
      if (!readable(listener)) {
        return;
      }
      const int peer = ::accept(listener, nullptr, nullptr);
      ares_server_hello hello {};
      hello.version_major = ARES_STREAM_VERSION_MAJOR;
      hello.width = 64;
      hello.height = 64;
      send(peer, hello, ARES_SERVER_HELLO);

      ares_server_frame frame {};
      frame.pool_id = 1;
      std::array<std::uint8_t, ARES_MAX_MESSAGE_SIZE> data;
      while (readable(peer) && ::recv(peer, data.data(), data.size(), 0) > 0) {
        ares_msg_header header;
        std::memcpy(&header, data.data(), sizeof(header));
        if (header.type == ARES_CLIENT_CONFIGURE) {
          ares_server_pool pool {};
          pool.pool_id = 1;
          pool.slot_count = ARES_MIN_SLOTS;
          pool.width = 64;
          pool.height = 64;
          pool.drm_format = DRM_FORMAT_XRGB8888;
          send(peer, pool, ARES_SERVER_POOL);
          const int buffer_fd = ::memfd_create("slot", MFD_CLOEXEC);
          ares_server_buffer buffer {};
          buffer.pool_id = 1;
          buffer.strides[0] = 256;
          send(peer, buffer, ARES_SERVER_BUFFER, buffer_fd);
          ::close(buffer_fd);
          send(peer, frame, ARES_SERVER_FRAME);
        } else if (header.type == ARES_CLIENT_REQUEST_FRAME) {
          std::lock_guard lock {mutex};
          requests.push_back(clock_type::now());
          if (requests.size() == 1) {
            send(peer, frame, ARES_SERVER_FRAME);
          }
        }
      }
      ::close(peer);
    }

    int listener {-1};
    std::atomic_bool stop {false};
    std::mutex mutex;
    std::vector<clock_type::time_point> requests;
    std::thread server;
  };

  /** Capture for run_for under a curtain of reveal_after (none: no curtain); when the requests came, from its draw. */
  std::optional<std::vector<std::chrono::milliseconds>> capture_still(const std::string &poll_mode, std::optional<std::chrono::milliseconds> reveal_after, std::chrono::milliseconds run_for) {
    const auto saved_poll = config::video.gamescope_stream_poll;
    config::video.gamescope_stream_poll = poll_mode;
    fake_gamescope_t gamescope;
    video::config_t config {};
    config.width = 64;
    config.height = 64;
    config.framerate = 60;
    config.gamescope_stream_socket = gamescope.path;
    auto display = platf::gamescope_stream::display(platf::mem_type_e::vaapi, config);
    config::video.gamescope_stream_poll = saved_poll;
    if (!display) {
      return std::nullopt;
    }

    const auto session = platf::gamescope_stream::session_for(gamescope.path);
    const auto drawn = clock_type::now();
    if (reveal_after) {
      session->draw_curtain(*reveal_after, "test");
    }
    bool cursor = false;
    display->capture(
      [&](std::shared_ptr<platf::img_t> &&, bool) {
        return clock_type::now() - drawn < run_for;
      },
      [&](std::shared_ptr<platf::img_t> &out) {
        out = display->alloc_img();
        return true;
      },
      &cursor
    );
    std::vector<std::chrono::milliseconds> times;
    for (const auto at : gamescope.late_requests()) {
      times.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(at - drawn));
    }
    display.reset();
    platf::gamescope_stream::forget_session(gamescope.path);
    return times;
  }
}  // namespace

class GamescopeStreamCurtain: public testing::TestWithParam<const char *> {};

TEST_P(GamescopeStreamCurtain, LiftingOverAStillPictureAsksForOneFrame) {
  const auto requests = capture_still(GetParam(), 500ms, 1200ms);
  if (!requests) {
    GTEST_SKIP() << "No VA-API GPU";
  }
  ASSERT_EQ(requests->size(), 1u);
  EXPECT_GE(requests->front(), 500ms);
}

TEST_P(GamescopeStreamCurtain, AsksNothingWhileHeldBackOrWithoutACurtain) {
  const auto held = capture_still(GetParam(), 0ms, 600ms);
  if (!held) {
    GTEST_SKIP() << "No VA-API GPU";
  }
  EXPECT_TRUE(held->empty());
  EXPECT_TRUE(capture_still(GetParam(), std::nullopt, 600ms)->empty());
}

INSTANTIATE_TEST_SUITE_P(PollModes, GamescopeStreamCurtain, testing::Values("events", "timer"));
