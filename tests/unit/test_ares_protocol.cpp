/**
 * @file tests/unit/test_ares_protocol.cpp
 * @brief The stream protocol's version: how it is read and when two of them work together.
 */
#include "../tests_common.h"

#include <src/ares_protocol.h>

using ares_protocol::match;
using ares_protocol::match_e;
using ares_protocol::numbers_t;
using ares_protocol::parse;

TEST(AresProtocol, ReadsThreeNumbers) {
  EXPECT_EQ(parse("1.6.0"), (numbers_t {1, 6, 0}));
  EXPECT_EQ(parse("12.0.345"), (numbers_t {12, 0, 345}));
  EXPECT_TRUE(parse(ares_protocol::version));
}

TEST(AresProtocol, AnythingElseIsNoVersion) {
  for (const auto *text : {"", "1", "1.6", "1.6.", "1.6.0.0", "1.6.0-rc1", "v1.6.0", " 1.6.0", "1..0", "-1.6.0", "+1.6.0", "1.6.99999999999"}) {
    EXPECT_FALSE(parse(text)) << text;
  }
}

TEST(AresProtocol, OnlyTheMajorDecides) {
  EXPECT_EQ(match({1, 0, 0}, {1, 6, 0}), match_e::compatible);
  EXPECT_EQ(match({1, 9, 3}, {1, 6, 0}), match_e::compatible);
  EXPECT_EQ(match({2, 0, 0}, {1, 6, 0}), match_e::update_host);
  EXPECT_EQ(match({1, 9, 0}, {2, 0, 0}), match_e::update_client);
}

TEST(AresProtocol, TheLogNamesTheSideToUpdate) {
  EXPECT_EQ(ares_protocol::describe(ares_protocol::version)->find("incompatible"), std::string::npos);
  EXPECT_NE(ares_protocol::describe("99.0.0")->find("update Ares"), std::string::npos);
  EXPECT_NE(ares_protocol::describe("0.1.0")->find("update the client"), std::string::npos);
}

TEST(AresProtocol, OtherClientsSendNoneAndNothingIsSaid) {
  EXPECT_FALSE(ares_protocol::describe(""));
  EXPECT_FALSE(ares_protocol::describe("1.6.0\nforged line"));
}
