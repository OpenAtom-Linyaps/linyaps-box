// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include <gmock/gmock.h>

#include "gtest_compat.h" // IWYU pragma: keep
#include "linyaps_box/command/options.h"

#include <csignal>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

auto parse(std::vector<std::string> args) -> linyaps_box::command::parse_outcome
{
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (auto &arg : args) {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);

    return linyaps_box::command::parse(static_cast<int>(args.size()), argv.data());
}

auto make_temp_file(std::string_view name) -> std::filesystem::path
{
    auto path = std::filesystem::path{ testing::TempDir() } / std::string{ name };
    std::ofstream{ path } << "{}";
    return path;
}

struct exec_case
{
    std::string_view name;
    std::vector<std::string> flags;
    std::vector<std::string> expected_envs;
    std::size_t expected_caps;
};

struct unknown_option_case
{
    std::string_view name;
    std::vector<std::string> args;
    std::string_view option;
};

class CommandParseTest : public testing::TestWithParam<exec_case>
{
};

TEST_P(CommandParseTest, ExecDoesNotSwallowContainer)
{
    const auto &c = GetParam();

    std::vector<std::string> args{ "ll-box", "exec" };
    args.insert(args.end(), c.flags.begin(), c.flags.end());
    args.insert(args.end(), { "ctr", "echo", "hi" });

    auto outcome = parse(std::move(args));
    ASSERT_TRUE(outcome.has_value());

    const auto &exec = std::get<linyaps_box::command::exec_command>(outcome->subcommand);
    EXPECT_EQ(exec.ID, "ctr");
    EXPECT_THAT(exec.envs, testing::ElementsAreArray(c.expected_envs));
    EXPECT_THAT(exec.command, testing::ElementsAre("echo", "hi"));
    EXPECT_EQ(exec.caps.has_value() ? exec.caps->size() : 0U, c.expected_caps);
}

INSTANTIATE_TEST_SUITE_P(
  Exec,
  CommandParseTest,
  testing::Values(exec_case{ "SingleEnv", { "-e", "A=1" }, { "A=1" }, 0 },
                  exec_case{ "RepeatedEnvAndCaps",
                             { "-e", "A=1", "-e", "B=2", "-c", "CAP_CHOWN", "-c", "CAP_KILL" },
                             { "A=1", "B=2" },
                             2 }),
  [](const testing::TestParamInfo<exec_case> &info) {
      return std::string{ info.param.name };
  });

class scoped_env
{
public:
    scoped_env(const char *name, const char *value)
        : name_(name)
    {
        ::setenv(name, value, 1);
    }

    ~scoped_env() { ::unsetenv(name_); }

    scoped_env(const scoped_env &) = delete;
    auto operator=(const scoped_env &) -> scoped_env & = delete;
    scoped_env(scoped_env &&) = delete;
    auto operator=(scoped_env &&) -> scoped_env & = delete;

private:
    const char *name_;
};

} // namespace

TEST(CommandParse, LoggingOptionsDefaults)
{
    auto outcome = parse({ "ll-box", "list" });
    ASSERT_TRUE(outcome.has_value());

    const auto &opts = *outcome;
    EXPECT_THAT(opts.logging.destinations, testing::IsEmpty());
    EXPECT_EQ(opts.logging.level, linyaps_box::log::default_level);
    EXPECT_EQ(opts.logging.format, linyaps_box::log::output_format::text);
    EXPECT_FALSE(opts.logging.cee_syslog);
    EXPECT_EQ(opts.execution.manager, linyaps_box::cgroup_manager_t::disabled);
}

TEST(CommandParse, LogDestinationsAccumulate)
{
    auto outcome = parse({ "ll-box", "--log", "stderr", "--log", "syslog:x", "list" });
    ASSERT_TRUE(outcome.has_value());

    const auto &destinations = outcome->logging.destinations;
    ASSERT_THAT(destinations, testing::SizeIs(2));
    EXPECT_EQ(destinations[0].type, linyaps_box::log::sink_spec::kind::stderr_);
    EXPECT_EQ(destinations[1].type, linyaps_box::log::sink_spec::kind::syslog);
    EXPECT_EQ(destinations[1].target, "x");
}

TEST(CommandParse, AcceptsSingleSyslogDestination)
{
    auto outcome =
      parse({ "ll-box", "--log", "syslog:a", "--log", "file:/tmp/ll-box.log", "list" });
    ASSERT_TRUE(outcome.has_value());

    const auto &destinations = outcome->logging.destinations;
    ASSERT_THAT(destinations, testing::SizeIs(2));
    EXPECT_EQ(destinations[0].type, linyaps_box::log::sink_spec::kind::syslog);
    EXPECT_EQ(destinations[1].type, linyaps_box::log::sink_spec::kind::file);
}

TEST(CommandParse, AcceptsOneOfEachDestination)
{
    auto outcome = parse({ "ll-box",
                           "--log",
                           "stderr",
                           "--log",
                           "file:/tmp/ll-box.log",
                           "--log",
                           "syslog:x",
                           "list" });
    ASSERT_TRUE(outcome.has_value());
    EXPECT_THAT(outcome->logging.destinations, testing::SizeIs(3));
}

TEST(CommandParse, RejectsDuplicateStderrDestinations)
{
    auto outcome = parse({ "ll-box", "--log", "stderr", "--log", "stderr", "list" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, RejectsDuplicateFileDestinations)
{
    auto outcome =
      parse({ "ll-box", "--log", "file:/tmp/ll-box-a.log", "--log", "/tmp/ll-box-b.log", "list" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, RejectsMultipleSyslogDestinations)
{
    auto outcome = parse({ "ll-box", "--log", "syslog:a", "--log", "syslog:b", "list" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, LogDestinationFromEnvironment)
{
    const scoped_env env("LINYAPS_BOX_LOG_DESTINATION", "stderr");

    auto outcome = parse({ "ll-box", "list" });
    ASSERT_TRUE(outcome.has_value());
    ASSERT_THAT(outcome->logging.destinations, testing::SizeIs(1));
    EXPECT_EQ(outcome->logging.destinations[0].type, linyaps_box::log::sink_spec::kind::stderr_);
}

TEST(CommandParse, LogDestinationFile)
{
    const auto path = std::filesystem::path{ testing::TempDir() } / "ll-box-cli-test.log";

    auto outcome = parse({ "ll-box", "--log", "file:" + path.string(), "list" });
    ASSERT_TRUE(outcome.has_value());

    ASSERT_THAT(outcome->logging.destinations, testing::SizeIs(1));
    EXPECT_EQ(outcome->logging.destinations[0].type, linyaps_box::log::sink_spec::kind::file);
    EXPECT_EQ(outcome->logging.destinations[0].target, path.string());
}

TEST(CommandParse, LogLevelAcceptsWarningAlias)
{
    auto outcome = parse({ "ll-box", "--log-level", "warning", "list" });
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome->logging.level, linyaps_box::log::level::warn);
}

TEST(CommandParse, UnknownOption)
{
    auto outcome = parse({ "ll-box", "--bogus" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, LogDestinationRejectsInvalid)
{
    auto outcome = parse({ "ll-box", "--log", "bogus:x", "list" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, LogDoesNotSwallowPositionals)
{
    auto outcome = parse({ "ll-box", "--log", "stderr", "foo", "list" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, UnknownCommand)
{
    auto outcome = parse({ "ll-box", "badcmd" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, RequiresSubcommand)
{
    auto outcome = parse({ "ll-box" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, ListRejectsExtraPositional)
{
    auto outcome = parse({ "ll-box", "list", "extra" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, RejectsMultipleSubcommands)
{
    auto outcome = parse({ "ll-box", "list", "run", "ctr" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

TEST(CommandParse, ExecAcceptsDoubleDash)
{
    auto outcome = parse({ "ll-box", "exec", "--", "ctr", "echo", "hi" });
    ASSERT_TRUE(outcome.has_value());

    const auto &exec = std::get<linyaps_box::command::exec_command>(outcome->subcommand);
    EXPECT_EQ(exec.ID, "ctr");
    EXPECT_THAT(exec.command, testing::ElementsAre("echo", "hi"));
}

TEST(CommandParse, ExecDoubleDashKeepsCommandFlags)
{
    auto outcome = parse({ "ll-box", "exec", "--", "ctr", "echo", "--help" });
    ASSERT_TRUE(outcome.has_value());

    const auto &exec = std::get<linyaps_box::command::exec_command>(outcome->subcommand);
    EXPECT_EQ(exec.ID, "ctr");
    EXPECT_THAT(exec.command, testing::ElementsAre("echo", "--help"));
}

TEST(CommandParse, ExecAcceptsProcessAndCommand)
{
    const auto process_file = make_temp_file("ll-box-process-with-command.json");
    auto outcome =
      parse({ "ll-box", "exec", "--process", process_file.string(), "ctr", "echo", "hi" });
    ASSERT_TRUE(outcome.has_value());

    const auto &exec = std::get<linyaps_box::command::exec_command>(outcome->subcommand);
    EXPECT_EQ(exec.ID, "ctr");
    ASSERT_TRUE(exec.process_file.has_value());
    EXPECT_EQ(*exec.process_file, process_file);
    EXPECT_THAT(exec.command, testing::ElementsAre("echo", "hi"));
}

TEST(CommandParse, ExecAcceptsProcessWithoutCommand)
{
    const auto process_file = make_temp_file("ll-box-process-without-command.json");
    auto outcome = parse({ "ll-box", "exec", "--process", process_file.string(), "ctr" });
    ASSERT_TRUE(outcome.has_value());

    const auto &exec = std::get<linyaps_box::command::exec_command>(outcome->subcommand);
    EXPECT_EQ(exec.ID, "ctr");
    EXPECT_TRUE(exec.command.empty());
}

TEST(CommandParse, ExecRequiresCommandOrProcess)
{
    EXPECT_FALSE(parse({ "ll-box", "exec", "ctr" }).has_value());
}

TEST(CommandParse, KillDefaultsToTerm)
{
    auto outcome = parse({ "ll-box", "kill", "ctr" });
    ASSERT_TRUE(outcome.has_value());

    const auto &kill = std::get<linyaps_box::command::kill_command>(outcome->subcommand);
    EXPECT_EQ(kill.container, "ctr");
    EXPECT_EQ(kill.signal.native(), SIGTERM);
}

TEST(CommandParse, KillAcceptsNumericSignal)
{
    auto outcome = parse({ "ll-box", "kill", "ctr", "9" });
    ASSERT_TRUE(outcome.has_value());

    const auto &kill = std::get<linyaps_box::command::kill_command>(outcome->subcommand);
    EXPECT_EQ(kill.signal.native(), SIGKILL);
}

class KillUnknownOptionTest : public testing::TestWithParam<unknown_option_case>
{
};

TEST_P(KillUnknownOptionTest, ReportsUnknownOptionBeforeInvalidSignal)
{
    testing::internal::CaptureStderr();
    auto outcome = parse(GetParam().args);
    const auto stderr_text = testing::internal::GetCapturedStderr();

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
    EXPECT_THAT(stderr_text, testing::HasSubstr(std::string{ GetParam().option }));
    EXPECT_THAT(stderr_text, testing::Not(testing::HasSubstr("invalid signal")));
}

INSTANTIATE_TEST_SUITE_P(
  Kill,
  KillUnknownOptionTest,
  testing::Values(
    unknown_option_case{
      "ParentOption", { "ll-box", "--bogus", "kill", "ctr", "BADSIG" }, "--bogus" },
    unknown_option_case{
      "ChildOptionBeforeContainer", { "ll-box", "kill", "--bogus", "ctr", "BADSIG" }, "--bogus" },
    unknown_option_case{
      "ChildOptionAfterContainer", { "ll-box", "kill", "ctr", "BADSIG", "--bogus" }, "--bogus" },
    unknown_option_case{ "UnsupportedSignalOption",
                         { "ll-box", "kill", "--signal", "KILL", "ctr", "BADSIG" },
                         "--signal" },
    unknown_option_case{
      "UnsupportedShortSignalOption", { "ll-box", "kill", "-s", "KILL", "ctr", "BADSIG" }, "-s" }),
  [](const testing::TestParamInfo<unknown_option_case> &info) {
      return std::string{ info.param.name };
  });

TEST(CommandParse, KillRejectsInvalidSignal)
{
    auto outcome = parse({ "ll-box", "kill", "ctr", "BADSIG" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}
