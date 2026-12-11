// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "gtest_compat.h" // IWYU pragma: keep
#include "linyaps_box/log/sink_spec.h"

#include <string>
#include <string_view>

namespace {

using linyaps_box::log::sink_spec;

struct valid_case
{
    std::string_view name;
    std::string_view input;
    sink_spec::kind type;
    std::string target;
};

class SinkSpecTest : public testing::TestWithParam<valid_case>
{
};

TEST_P(SinkSpecTest, ParsesValidInput)
{
    const auto &c = GetParam();
    const auto spec = sink_spec::parse(c.input);
    ASSERT_TRUE(spec.has_value());
    EXPECT_EQ(spec->type, c.type);
    EXPECT_EQ(spec->target, c.target);
}

INSTANTIATE_TEST_SUITE_P(
  Valid,
  SinkSpecTest,
  testing::Values(
    valid_case{ "Stderr", "stderr", sink_spec::kind::stderr_, "" },
    valid_case{ "BarePath", "/tmp/app.log", sink_spec::kind::file, "/tmp/app.log" },
    valid_case{ "FileScheme", "file:/var/log/app.log", sink_spec::kind::file, "/var/log/app.log" },
    valid_case{ "SyslogScheme", "syslog:ll-box", sink_spec::kind::syslog, "ll-box" },
    valid_case{ "ColonInTarget", "file:/tmp/a:b.log", sink_spec::kind::file, "/tmp/a:b.log" }),
  [](const testing::TestParamInfo<valid_case> &info) {
      return std::string{ info.param.name };
  });

struct invalid_case
{
    std::string_view name;
    std::string_view input;
};

class SinkSpecInvalidTest : public testing::TestWithParam<invalid_case>
{
};

TEST_P(SinkSpecInvalidTest, RejectsInvalidInput)
{
    EXPECT_FALSE(sink_spec::parse(GetParam().input).has_value());
}

INSTANTIATE_TEST_SUITE_P(Invalid,
                         SinkSpecInvalidTest,
                         testing::Values(invalid_case{ "Empty", "" },
                                         invalid_case{ "EmptyFile", "file:" },
                                         invalid_case{ "EmptySyslog", "syslog:" },
                                         invalid_case{ "UnknownScheme", "bogus:x" }),
                         [](const testing::TestParamInfo<invalid_case> &info) {
                             return std::string{ info.param.name };
                         });

} // namespace
