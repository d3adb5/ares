/**
 * @file tests/unit/test_stream_pause.cpp
 * @brief The stream pause message and the paused client's timeout.
 */
#include <src/stream_pause.h>

#include "../tests_common.h"

#include <string>

import ares.client_link_monitor;

using namespace std::chrono_literals;

namespace {
  std::string message(unsigned version, unsigned state, unsigned keepalive) {
    return std::string {static_cast<char>(version), static_cast<char>(state), static_cast<char>(keepalive & 0xFF),
                        static_cast<char>(keepalive >> 8), 0, 0, 0, 0};
  }
}  // namespace

TEST(StreamPause, ParsesPauseAndResume) {
  const auto pause = stream_pause::parse(message(1, 1, 300));
  ASSERT_TRUE(pause);
  EXPECT_TRUE(pause->paused);
  EXPECT_EQ(pause->keepalive, 300s);

  const auto resume = stream_pause::parse(message(1, 0, 0));
  ASSERT_TRUE(resume);
  EXPECT_FALSE(resume->paused);
}

TEST(StreamPause, RefusesMalformedMessages) {
  EXPECT_FALSE(stream_pause::parse(""));
  EXPECT_FALSE(stream_pause::parse(message(1, 1, 5).substr(0, 3)));
  EXPECT_FALSE(stream_pause::parse(message(0, 1, 5)));
  EXPECT_FALSE(stream_pause::parse(message(1, 2, 5)));
  // A later version with the same first fields is understood.
  EXPECT_TRUE(stream_pause::parse(message(2, 1, 5)));
}

TEST(StreamPause, PausedClientMayStayQuietForThreeKeepalives) {
  stream_pause::state_t state;
  EXPECT_EQ(state.ping_timeout(10s), 10s);

  state.apply({true, 0s});
  EXPECT_TRUE(state.on());
  EXPECT_EQ(state.ping_timeout(10s), 10s);

  state.apply({true, 2s});
  EXPECT_EQ(state.ping_timeout(10s), 10s);

  state.apply({true, 20s});
  EXPECT_EQ(state.ping_timeout(10s), 60s);

  state.apply({true, 600s});
  EXPECT_EQ(state.ping_timeout(10s), stream_pause::longest_window);

  state.apply({false, 20s});
  EXPECT_FALSE(state.on());
  EXPECT_EQ(state.ping_timeout(10s), 10s);
}

TEST(StreamPause, PausedClientKeepsItsInput) {
  stream::client_link_monitor_t link;
  stream_pause::state_t state;
  const auto t0 = stream::client_link_monitor_t::clock::time_point {};
  const auto limit = stream::client_link_monitor_t::input_release_threshold;
  link.on_periodic_ping();
  link.on_message(t0);

  state.apply({true, 20s});
  EXPECT_FALSE(state.should_release_input(link, t0 + limit, t0));
  EXPECT_FALSE(state.should_release_input(link, t0 + 19s, t0));

  // The resume message ends the silence, so the pause's length doesn't count after it.
  link.on_message(t0 + 20s);
  state.apply({false, 0s});
  EXPECT_FALSE(state.should_release_input(link, t0 + 20s + limit - 1ms, t0));
  EXPECT_TRUE(state.should_release_input(link, t0 + 20s + limit, t0));
}
