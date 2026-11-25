/**
 * @file tests/unit/test_stream_policy.cpp
 * @brief The still-picture encode rate.
 */
#include <src/stream_policy.h>

#include "../tests_common.h"

using namespace std::chrono_literals;

TEST(StreamPolicy, StillPictureKeepsTheActiveRateWhileConvergingThenIdles) {
  const stream_policy::clock::time_point t0 {1000s};
  stream_policy::still_pacer_t idles {41ms, true};
  idles.new_picture(t0);
  EXPECT_EQ(idles.wait(t0 + 100ms), 41ms);
  EXPECT_EQ(idles.wait(t0 + 499ms), 41ms);
  EXPECT_EQ(idles.wait(t0 + 500ms), 500ms);
  idles.new_picture(t0 + 2s);
  EXPECT_EQ(idles.wait(t0 + 2s), 41ms);

  stream_policy::still_pacer_t today {41ms, false};
  today.new_picture(t0);
  EXPECT_EQ(today.wait(t0 + 10s), 41ms);
}
