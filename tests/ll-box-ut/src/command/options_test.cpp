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
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using linyaps_box::log::sink_spec;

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

struct exec_option_case
{
    std::string_view name;
    std::vector<std::string> flags;
    std::vector<std::string> expected_envs;
    std::vector<std::string> expected_caps;
};

class ExecOptionParseTest : public testing::TestWithParam<exec_option_case>
{
};

TEST_P(ExecOptionParseTest, OptionsBeforeContainerDoNotSwallowIt)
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

    if (c.expected_caps.empty()) {
        EXPECT_FALSE(exec.caps.has_value());
    } else {
        ASSERT_TRUE(exec.caps.has_value());
        EXPECT_THAT(*exec.caps, testing::ElementsAreArray(c.expected_caps));
    }
}

INSTANTIATE_TEST_SUITE_P(
  Exec,
  ExecOptionParseTest,
  testing::Values(exec_option_case{ "SingleEnv", { "-e", "A=1" }, { "A=1" }, { } },
                  exec_option_case{
                    "RepeatedEnvAndCaps",
                    { "-e", "A=1", "-e", "B=2", "-c", "CAP_CHOWN", "-c", "CAP_KILL" },
                    { "A=1", "B=2" },
                    { "CAP_CHOWN", "CAP_KILL" } }),
  [](const testing::TestParamInfo<exec_option_case> &info) {
      return std::string{ info.param.name };
  });

struct destination_expectation
{
    sink_spec::kind type;
    std::string target;
};

struct accepted_destinations_case
{
    std::string_view name;
    std::vector<std::string> values;
    std::vector<destination_expectation> expected;
};

class AcceptedLogDestinationsTest : public testing::TestWithParam<accepted_destinations_case>
{
};

TEST_P(AcceptedLogDestinationsTest, ParsesDestinations)
{
    const auto &c = GetParam();

    std::vector<std::string> args{ "ll-box" };
    for (const auto &value : c.values) {
        args.emplace_back("--log");
        args.emplace_back(value);
    }
    args.emplace_back("list");

    auto outcome = parse(std::move(args));
    ASSERT_TRUE(outcome.has_value());

    const auto &destinations = outcome->logging.destinations;
    ASSERT_EQ(destinations.size(), c.expected.size());
    for (std::size_t i = 0; i < c.expected.size(); ++i) {
        SCOPED_TRACE(i);
        EXPECT_EQ(destinations[i].type, c.expected[i].type);
        EXPECT_EQ(destinations[i].target, c.expected[i].target);
    }
}

INSTANTIATE_TEST_SUITE_P(
  Log,
  AcceptedLogDestinationsTest,
  testing::Values(
    accepted_destinations_case{
      "Stderr", { "stderr" }, { destination_expectation{ sink_spec::kind::stderr_, "" } } },
    accepted_destinations_case{
      "File",
      { "file:/tmp/ll-box.log" },
      { destination_expectation{ sink_spec::kind::file, "/tmp/ll-box.log" } } },
    accepted_destinations_case{ "StderrAndSyslog",
                                { "stderr", "syslog:x" },
                                { destination_expectation{ sink_spec::kind::stderr_, "" },
                                  destination_expectation{ sink_spec::kind::syslog, "x" } } },
    accepted_destinations_case{
      "SyslogAndFile",
      { "syslog:a", "file:/tmp/ll-box.log" },
      { destination_expectation{ sink_spec::kind::syslog, "a" },
        destination_expectation{ sink_spec::kind::file, "/tmp/ll-box.log" } } },
    accepted_destinations_case{
      "OneOfEach",
      { "stderr", "file:/tmp/ll-box.log", "syslog:x" },
      { destination_expectation{ sink_spec::kind::stderr_, "" },
        destination_expectation{ sink_spec::kind::file, "/tmp/ll-box.log" },
        destination_expectation{ sink_spec::kind::syslog, "x" } } }),
  [](const testing::TestParamInfo<accepted_destinations_case> &info) {
      return std::string{ info.param.name };
  });

struct rejected_destinations_case
{
    std::string_view name;
    std::vector<std::string> values;
};

class RejectedLogDestinationsTest : public testing::TestWithParam<rejected_destinations_case>
{
};

TEST_P(RejectedLogDestinationsTest, Rejects)
{
    const auto &c = GetParam();

    std::vector<std::string> args{ "ll-box" };
    for (const auto &value : c.values) {
        args.emplace_back("--log");
        args.emplace_back(value);
    }
    args.emplace_back("list");

    auto outcome = parse(std::move(args));
    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

INSTANTIATE_TEST_SUITE_P(
  Log,
  RejectedLogDestinationsTest,
  testing::Values(rejected_destinations_case{ "DuplicateStderr", { "stderr", "stderr" } },
                  rejected_destinations_case{ "DuplicateFile",
                                              { "file:/tmp/a.log", "/tmp/b.log" } },
                  rejected_destinations_case{ "DuplicateSyslog", { "syslog:a", "syslog:b" } },
                  rejected_destinations_case{ "InvalidScheme", { "bogus:x" } }),
  [](const testing::TestParamInfo<rejected_destinations_case> &info) {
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
}

TEST(CommandParse, ExecutionOptionsDefaults)
{
    auto outcome = parse({ "ll-box", "list" });
    ASSERT_TRUE(outcome.has_value());
    EXPECT_EQ(outcome->execution.manager, linyaps_box::cgroup_manager_t::disabled);
}

TEST(CommandParse, LogDestinationFromEnvironment)
{
    const scoped_env env("LINYAPS_BOX_LOG_DESTINATION", "stderr");

    auto outcome = parse({ "ll-box", "list" });
    ASSERT_TRUE(outcome.has_value());
    ASSERT_THAT(outcome->logging.destinations, testing::SizeIs(1));
    EXPECT_EQ(outcome->logging.destinations[0].type, linyaps_box::log::sink_spec::kind::stderr_);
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

struct exec_double_dash_case
{
    std::string_view name;
    std::vector<std::string> command;
};

class ExecDoubleDashTest : public testing::TestWithParam<exec_double_dash_case>
{
};

TEST_P(ExecDoubleDashTest, KeepsCommandArguments)
{
    const auto &c = GetParam();

    std::vector<std::string> args{ "ll-box", "exec", "--", "ctr" };
    args.insert(args.end(), c.command.begin(), c.command.end());

    auto outcome = parse(std::move(args));
    ASSERT_TRUE(outcome.has_value());

    const auto &exec = std::get<linyaps_box::command::exec_command>(outcome->subcommand);
    EXPECT_EQ(exec.ID, "ctr");
    EXPECT_THAT(exec.command, testing::ElementsAreArray(c.command));
}

INSTANTIATE_TEST_SUITE_P(Exec,
                         ExecDoubleDashTest,
                         testing::Values(exec_double_dash_case{ "Plain", { "echo", "hi" } },
                                         exec_double_dash_case{ "KeepsFlags",
                                                                { "echo", "--help" } }),
                         [](const testing::TestParamInfo<exec_double_dash_case> &info) {
                             return std::string{ info.param.name };
                         });

struct exec_process_source_case
{
    std::string_view name;
    std::vector<std::string> tail;
    std::vector<std::string> expected_command;
};

class ExecProcessSourceTest : public testing::TestWithParam<exec_process_source_case>
{
};

TEST_P(ExecProcessSourceTest, ParsesBothSources)
{
    const auto &c = GetParam();

    std::vector<std::string> args{
        "ll-box", "exec", "--process", "/tmp/ll-box-process.json", "ctr",
    };
    args.insert(args.end(), c.tail.begin(), c.tail.end());

    auto outcome = parse(std::move(args));
    ASSERT_TRUE(outcome.has_value());

    const auto &exec = std::get<linyaps_box::command::exec_command>(outcome->subcommand);
    EXPECT_EQ(exec.ID, "ctr");
    ASSERT_TRUE(exec.process_file.has_value());
    EXPECT_EQ(*exec.process_file, std::filesystem::path{ "/tmp/ll-box-process.json" });
    EXPECT_THAT(exec.command, testing::ElementsAreArray(c.expected_command));
}

INSTANTIATE_TEST_SUITE_P(Exec,
                         ExecProcessSourceTest,
                         testing::Values(exec_process_source_case{ "ProcessOnly", { }, { } },
                                         exec_process_source_case{ "ProcessAndCommand",
                                                                   { "echo", "hi" },
                                                                   { "echo", "hi" } }),
                         [](const testing::TestParamInfo<exec_process_source_case> &info) {
                             return std::string{ info.param.name };
                         });

TEST(CommandParse, ExecRequiresCommandOrProcess)
{
    auto outcome = parse({ "ll-box", "exec", "ctr" });

    EXPECT_FALSE(outcome.has_value());
    EXPECT_EQ(outcome.error(), EXIT_FAILURE);
}

struct deferred_filesystem_case
{
    std::string_view name;
    std::vector<std::string> args;
};

class DeferredFilesystemValidationTest : public testing::TestWithParam<deferred_filesystem_case>
{
};

TEST_P(DeferredFilesystemValidationTest, Parses)
{
    const auto outcome = parse(GetParam().args);
    EXPECT_TRUE(outcome.has_value());
}

INSTANTIATE_TEST_SUITE_P(
  Command,
  DeferredFilesystemValidationTest,
  testing::Values(
    deferred_filesystem_case{
      "ExecProcess", { "ll-box", "exec", "--process", "/nonexistent/process.json", "ctr" } },
    deferred_filesystem_case{ "RunBundle",
                              { "ll-box", "run", "--bundle", "/nonexistent/bundle", "ctr" } }),
  [](const testing::TestParamInfo<deferred_filesystem_case> &info) {
      return std::string{ info.param.name };
  });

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

struct unknown_option_case
{
    std::string_view name;
    std::vector<std::string> args;
    std::string_view option;
};

class KillUnknownOptionTest : public testing::TestWithParam<unknown_option_case>
{
};

TEST_P(KillUnknownOptionTest, ReportsUnknownOptionBeforeInvalidSignal)
{
    // The contract is diagnostic priority: an unknown option must not be
    // masked by an invalid SIGNAL error.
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
