// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/command/options.h"

#include "linyaps_box/command/enum_option.h"
#include "linyaps_box/config/oci_config.h"
#include "linyaps_box/utils/utils.h"
#include "linyaps_box/version.h"

#include <CLI/CLI.hpp>
#include <fmt/ostream.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include <unistd.h>

namespace {

namespace command = linyaps_box::command;

using command::enum_name;
using command::enum_transformer;

auto default_root_path() -> std::filesystem::path
{
    static const auto default_root = [] {
        if (auto *env = ::getenv("XDG_RUNTIME_DIR"); env != nullptr) {
            return std::filesystem::path{ env } / "linglong" / "box";
        }

        return std::filesystem::path("/run/user") / fmt::format("{}/linglong/box", ::geteuid());
    }();

    return default_root;
}

auto register_execution(CLI::App &app, command::execution_options &opts) -> void
{
    app.add_option("--root", opts.root, "Root directory for storage of container state")
      ->option_text("PATH")
      ->default_val(default_root_path());

    app
      .add_option("--cgroup-manager",
                  opts.manager,
                  "Cgroup manager to use (cgroupfs, systemd, disabled)")
      ->option_text("MANAGER")
      ->transform(enum_transformer<linyaps_box::cgroup_manager_t>(false))
      ->default_str(std::string{ enum_name(opts.manager) });
}

constexpr auto log_sink_name(linyaps_box::log::sink_spec::kind kind) -> std::string_view
{
    using sink_kind = linyaps_box::log::sink_spec::kind;

    switch (kind) {
    case sink_kind::stderr_:
        return "stderr";
    case sink_kind::file:
        return "file";
    case sink_kind::syslog:
        return "syslog";
    case sink_kind::journald:
        return "journald";
    }

    return "unknown";
}

auto log_level_alias(std::string &input) -> std::string // NOLINT
{
    // This alias is for compatibility with crun.
    if (linyaps_box::utils::equals_ignore_ascii_case(input, "warning")) {
        input = "warn";
    }

    return { };
}

auto register_logging(CLI::App &app, command::logging_options &opts) -> void
{
    app.add_option("--log-level", opts.level, "Set log level (fatal/error/warn/info/debug)")
      ->option_text("LEVEL")
      ->transform(enum_transformer<linyaps_box::log::level>(true))
      ->transform(CLI::Validator(log_level_alias, "", ""))
      ->envname("LINYAPS_BOX_LOG_LEVEL")
      ->default_str(std::string{ enum_name(opts.level) });

    app.add_option("--log-format", opts.format, "Set log format: text or json")
      ->option_text("FORMAT")
      ->envname("LINYAPS_BOX_LOG_FORMAT")
      ->transform(enum_transformer<linyaps_box::log::output_format>(true))
      ->default_str(std::string{ enum_name(opts.format) });

    std::string help = "Log destinations (stderr, [file:]PATH, syslog:ID";
#ifdef LINYAPS_BOX_ENABLE_SYSTEMD_INTEGRATION
    help += ", journald:ID";
#endif
    help += ", one per type)";

    app
      .add_option(
        "--log",
        [&opts](const CLI::results_t &values) {
            opts.destinations.reserve(values.size());

            for (const auto &value : values) {
                auto spec = linyaps_box::log::sink_spec::parse(value);
                if (UNLIKELY(!spec)) {
                    throw CLI::ValidationError("--log", "invalid log destination: " + value);
                }

                opts.destinations.push_back(std::move(spec).value());
            }

            return true;
        },
        std::move(help))
      ->type_name("SINK")
      ->type_size(1)
      ->expected(1)
      ->multi_option_policy(CLI::MultiOptionPolicy::TakeAll)
      ->allow_extra_args(false)
      ->envname("LINYAPS_BOX_LOG_DESTINATION");

    app.add_flag("--cee-syslog",
                 opts.cee_syslog,
                 "Prefix syslog messages with @cee: when --log-format=json");
}

template <typename Command>
struct command_binding
{
    Command value;
    CLI::App *app{ nullptr };
};

template <typename Variant>
struct bindings;

template <typename... Commands>
struct bindings<std::variant<Commands...>>
{
    using type = std::tuple<command_binding<Commands>...>;
};

template <typename Variant>
auto parse_commands(int argc, char **argv) -> command::parse_outcome
{
    // CLI11 binds references into these values. Move the selected command only
    // after parsing and all validation callbacks have completed.
    typename bindings<Variant>::type storage;
    command::execution_options execution;
    command::logging_options logging;
    CLI::App app("A simple OCI runtime implementation focused on desktop applications.", "ll-box");

    try {
        app.set_version_flag("-v,--version",
                             fmt::format("ll-box version {}\nspec: {}",
                                         LINYAPS_BOX_VERSION,
                                         linyaps_box::config::oci_config::version));
        // Allow zero commands so an unrecognized command can be reported as
        // such, but never accept more than one command per invocation.
        app.require_subcommand(0, 1);
        app.allow_extras();

        register_execution(app, execution);
        register_logging(app, logging);

        const auto register_command = [&app](auto &binding) {
            using command_t = std::decay_t<decltype(binding.value)>;
            binding.app = app.add_subcommand(std::string{ command_t::name },
                                             std::string{ command_t::description });
            // The parent allows extras only so it can report an unknown
            // command. Once a command has been selected, unknown options and
            // extra positional arguments must fail immediately.
            binding.app->allow_extras(false);
            binding.value.configure(*binding.app);
        };

        std::apply(
          [&](auto &...values) {
              (register_command(values), ...);
          },
          storage);

        argv = app.ensure_utf8(argv);
        app.parse(argc, argv);

        std::optional<command::commands> selected;
        const auto take_command = [&](auto &binding) {
            if (!binding.app->parsed()) {
                return;
            }

            if (UNLIKELY(binding.app->remaining_size() != 0)) {
                throw CLI::ExtrasError(binding.app->remaining());
            }

            if (UNLIKELY(selected.has_value())) {
                throw CLI::ValidationError("Only one subcommand may be specified");
            }

            selected.emplace(std::move(binding.value));
        };

        std::apply(
          [&](auto &...values) {
              (take_command(values), ...);
          },
          storage);

        if (!selected) {
            if (app.remaining_size() != 0) {
                for (const auto &arg : app.remaining()) {
                    if (arg == "--") {
                        continue;
                    }

                    if (UNLIKELY(!arg.empty() && arg.front() == '-')) {
                        throw CLI::ValidationError(fmt::format("unknown option: {}", arg));
                    }

                    throw CLI::ValidationError(fmt::format("unknown command: {}", arg));
                }
            }

            throw CLI::RequiredError("A subcommand");
        }

        if (app.remaining_size() != 0) {
            throw CLI::ExtrasError(app.remaining());
        }

        // Duplicate destinations of the same backend only duplicate output
        constexpr std::array kind_list{
            linyaps_box::log::sink_spec::kind::stderr_,
            linyaps_box::log::sink_spec::kind::file,
            linyaps_box::log::sink_spec::kind::syslog,
            linyaps_box::log::sink_spec::kind::journald,
        };

        for (const auto kind : kind_list) {
            const auto count = std::count_if(logging.destinations.cbegin(),
                                             logging.destinations.cend(),
                                             [kind](const auto &destination) {
                                                 return destination.type == kind;
                                             });
            if (UNLIKELY(count > 1)) {
                throw CLI::ValidationError(
                  "--log",
                  fmt::format("only one {} destination is supported", log_sink_name(kind)));
            }
        }

        // Unknown options and extra arguments at both levels are rejected
        // before semantic validation can mask them.
        std::visit(
          [](auto &cmd) {
              cmd.validate();
          },
          *selected);

        return command::options{
            std::move(selected).value(),
            std::move(execution),
            std::move(logging),
        };
    } catch (const CLI::ParseError &e) {
        return zeus::unexpected<int>{ app.exit(e) == 0 ? EXIT_SUCCESS : EXIT_FAILURE };
    } catch (const std::exception &e) {
        fmt::println(std::cerr, "failed to parse command line: {}", e.what());
        return zeus::unexpected<int>{ EXIT_FAILURE };
    } catch (...) {
        fmt::println(std::cerr, "failed to parse command line: unknown error");
        return zeus::unexpected<int>{ EXIT_FAILURE };
    }
}

} // namespace

auto linyaps_box::command::parse(int argc, char **argv) -> linyaps_box::command::parse_outcome
{
    return parse_commands<command::commands>(argc, argv);
}

auto linyaps_box::command::execute(commands cmd, const execution_options &execution) -> int
{
    return std::visit(
      [&execution](auto &&sub) -> int {
          return std::forward<decltype(sub)>(sub).execute(execution);
      },
      std::move(cmd));
}
