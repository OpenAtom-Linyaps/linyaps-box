// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "gtest_compat.h" // IWYU pragma: keep
#include "linyaps_box/command/parsers.h"

#include <csignal>
#include <string>
#include <string_view>

namespace {

using linyaps_box::command::parse_signal;
using linyaps_box::command::parse_user;

struct valid_signal_case
{
    std::string_view name;
    std::string_view input;
    int native;
};

class ParseSignalTest : public testing::TestWithParam<valid_signal_case>
{
};

TEST_P(ParseSignalTest, AcceptsValidInput)
{
    const auto &c = GetParam();
    const auto signal = parse_signal(c.input);
    ASSERT_TRUE(signal.has_value());
    EXPECT_EQ(signal->native(), c.native);
}

INSTANTIATE_TEST_SUITE_P(
  Valid,
  ParseSignalTest,
  testing::Values(valid_signal_case{ "Term", "TERM", SIGTERM },
                  valid_signal_case{ "SigTerm", "SIGTERM", SIGTERM },
                  valid_signal_case{ "LowerCaseTerm", "sigterm", SIGTERM },
                  valid_signal_case{ "MixedCaseTerm", "Term", SIGTERM },
                  valid_signal_case{ "NumericTerm", "15", SIGTERM },
                  valid_signal_case{ "CldAlias", "CLD", SIGCHLD },
                  valid_signal_case{ "IotAlias", "IOT", SIGABRT },
                  valid_signal_case{ "RtMinPlusOne", "RTMIN+1", SIGRTMIN + 1 },
                  valid_signal_case{ "RtMaxMinusOne", "RTMAX-1", SIGRTMAX - 1 }),
  [](const testing::TestParamInfo<valid_signal_case> &info) {
      return std::string{ info.param.name };
  });

struct invalid_signal_case
{
    std::string_view name;
    std::string_view input;
};

class ParseSignalInvalidTest : public testing::TestWithParam<invalid_signal_case>
{
};

TEST_P(ParseSignalInvalidTest, RejectsInvalidInput)
{
    EXPECT_FALSE(parse_signal(GetParam().input).has_value());
}

INSTANTIATE_TEST_SUITE_P(Invalid,
                         ParseSignalInvalidTest,
                         testing::Values(invalid_signal_case{ "Empty", "" },
                                         invalid_signal_case{ "Unknown", "NOPE" },
                                         invalid_signal_case{ "Zero", "0" },
                                         invalid_signal_case{ "Negative", "-1" },
                                         invalid_signal_case{ "RtMinPlus", "RTMIN+" },
                                         invalid_signal_case{ "RtMinOverflow", "RTMIN+999999" }),
                         [](const testing::TestParamInfo<invalid_signal_case> &info) {
                             return std::string{ info.param.name };
                         });

struct valid_user_case
{
    std::string_view name;
    std::string_view input;
    uid_t uid;
    gid_t gid;
};

class ParseUserTest : public testing::TestWithParam<valid_user_case>
{
};

TEST_P(ParseUserTest, AcceptsValidInput)
{
    const auto &c = GetParam();
    const auto spec = parse_user(c.input);
    ASSERT_TRUE(spec.has_value());
    EXPECT_EQ(spec->uid, c.uid);
    EXPECT_EQ(spec->gid, c.gid);
}

INSTANTIATE_TEST_SUITE_P(Valid,
                         ParseUserTest,
                         testing::Values(valid_user_case{ "Uid", "1000", 1000, 1000 },
                                         valid_user_case{ "UidGid", "1000:2000", 1000, 2000 },
                                         valid_user_case{ "Zero", "0", 0, 0 },
                                         valid_user_case{ "Max", "65534:65534", 65534, 65534 }),
                         [](const testing::TestParamInfo<valid_user_case> &info) {
                             return std::string{ info.param.name };
                         });

struct invalid_user_case
{
    std::string_view name;
    std::string_view input;
};

class ParseUserInvalidTest : public testing::TestWithParam<invalid_user_case>
{
};

TEST_P(ParseUserInvalidTest, RejectsInvalidInput)
{
    EXPECT_FALSE(parse_user(GetParam().input).has_value());
}

INSTANTIATE_TEST_SUITE_P(Invalid,
                         ParseUserInvalidTest,
                         testing::Values(invalid_user_case{ "Empty", "" },
                                         invalid_user_case{ "Colon", ":" },
                                         invalid_user_case{ "TrailingColon", "1000:" },
                                         invalid_user_case{ "LeadingColon", ":2000" },
                                         invalid_user_case{ "Alpha", "abc" },
                                         invalid_user_case{ "Negative", "-1" },
                                         invalid_user_case{ "AlphaGid", "1000:abc" },
                                         invalid_user_case{ "ExtraColon", "1000:2000:3000" }),
                         [](const testing::TestParamInfo<invalid_user_case> &info) {
                             return std::string{ info.param.name };
                         });

} // namespace
