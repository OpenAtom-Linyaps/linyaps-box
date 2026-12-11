// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/app.h"

#include "linyaps_box/command/options.h"
#include "linyaps_box/log/logger.h"
#include "linyaps_box/log/macro.h"
#include "linyaps_box/log/sink_factory.h"

#include <fmt/ostream.h>

#include <iostream>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace linyaps_box {

namespace {

auto initialize_logger(linyaps_box::command::logging_options opts) -> bool
try {
    auto &logger = log::global_logger::instance();
    logger.set_level(opts.level);

    const auto fmt = opts.format;

    if (opts.destinations.empty()) {
        std::vector<std::unique_ptr<log::sink>> sinks;
        sinks.push_back(
          log::make_sink(log::sink_spec{ log::sink_spec::kind::stderr_, { } }, fmt, false));

        logger.set_sinks(std::move(sinks));
        return true;
    }

    std::vector<std::unique_ptr<log::sink>> sinks;
    sinks.reserve(opts.destinations.size());
    for (auto &spec : opts.destinations) {
        sinks.push_back(log::make_sink(std::move(spec), fmt, opts.cee_syslog));
    }

    logger.set_sinks(std::move(sinks));
    return true;
} catch (std::exception &e) {
    fmt::println(std::cerr, "failed to initialize logger: {}", e.what());
    return false;
} catch (...) {
    fmt::println(std::cerr, "failed to initialize logger: unknown exception");
    return false;
}

} // namespace

// The main function of the ll-box
// Command line arguments are parsed according to
// https://github.com/opencontainers/runtime-tools/blob/v0.9.0/docs/command-line-interface.md
auto main(int argc, char **argv) noexcept -> int
{
    auto outcome = command::parse(argc, argv);
    if (!outcome) {
        return outcome.error();
    }

    auto &opts = *outcome;

    if (!initialize_logger(std::move(opts.logging))) {
        return EXIT_FAILURE;
    }

    const bool is_exec = std::holds_alternative<command::exec_command>(opts.subcommand);

    // Reserve 255 for exec's own failures so that callers can
    // distinguish them from the exit code of the process run inside the container.
    const int failure_exit_code = is_exec ? 255 : EXIT_FAILURE;

    try {
        return command::execute(std::move(opts.subcommand), opts.execution);
    } catch (const std::exception &e) {
        LINYAPS_BOX_LOG_ERROR("Error: {}", e.what());
        return failure_exit_code;
    } catch (...) {
        LINYAPS_BOX_LOG_ERROR("Unknown error");
        return failure_exit_code;
    }
}

} // namespace linyaps_box
