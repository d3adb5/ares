/**
 * @file tests/unit/test_stream_pause.cpp
 * @brief The stream pause message and the paused client's timeout.
 */
#include <src/stream_pause.h>

#include "../tests_common.h"

#include <string>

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
