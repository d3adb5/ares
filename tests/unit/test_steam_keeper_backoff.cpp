/**
 * @file tests/unit/test_steam_keeper_backoff.cpp
 * @brief The Steam keeper's wait after a kept Steam exits.
 */
#include <src/steam_keeper_backoff.h>

#include "../tests_common.h"

using namespace std::chrono_literals;

TEST(SteamKeeperBackoff, AnExitAfterALongRunWaitsAfterExit) {
  proc::steam_keeper_backoff_t backoff;
  EXPECT_EQ(backoff.after_exit(2h).delay, 5s);
  EXPECT_EQ(backoff.after_exit(2h).delay, 5s);
}

TEST(SteamKeeperBackoff, QuickExitsDoubleTheWaitUpToTenMinutesAndLogOnce) {
  proc::steam_keeper_backoff_t backoff;
  const auto first = backoff.after_exit(500ms);
  EXPECT_EQ(first.delay, 5s);
  EXPECT_FALSE(first.backing_off);
  const auto second = backoff.after_exit(500ms);
  EXPECT_EQ(second.delay, 10s);
  EXPECT_TRUE(second.backing_off);
  EXPECT_EQ(backoff.after_exit(500ms).delay, 20s);
  EXPECT_FALSE(backoff.after_exit(59s).backing_off);  // 40 s
  for (int i = 0; i < 10; ++i) {
    backoff.after_exit(1s);
  }
  EXPECT_EQ(backoff.after_exit(1s).delay, 600s);
}

TEST(SteamKeeperBackoff, OneLongRunResetsTheBackoff) {
  proc::steam_keeper_backoff_t backoff;
  backoff.after_exit(1s);
  backoff.after_exit(1s);
  backoff.after_exit(1s);
  EXPECT_EQ(backoff.after_exit(60s).delay, 5s);
  EXPECT_EQ(backoff.after_exit(1s).delay, 5s);
  const auto again = backoff.after_exit(1s);
  EXPECT_EQ(again.delay, 10s);
  EXPECT_TRUE(again.backing_off);
}
