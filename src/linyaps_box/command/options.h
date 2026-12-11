// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/command/common.h"
#include "linyaps_box/command/exec.h"
#include "linyaps_box/command/kill.h"
#include "linyaps_box/command/list.h"
#include "linyaps_box/command/run.h"
#include "linyaps_box/log/config.h"
#include "linyaps_box/log/sink_spec.h"

#include <zeus/expected.hpp>

#include <variant>
#include <vector>

namespace linyaps_box::command {

using commands = std::variant<list_command, run_command, exec_command, kill_command>;

struct logging_options
{
    std::vector<log::sink_spec> destinations;
    log::level level{ log::default_level };
    log::output_format format{ log::output_format::text };
    bool cee_syslog{ false };
};

struct options
{
    commands subcommand;
    execution_options execution;
    logging_options logging;
};

using parse_outcome = zeus::expected<options, int>;

[[nodiscard]] auto parse(int argc, char **argv) -> parse_outcome;

[[nodiscard]] auto execute(commands cmd, const execution_options &execution) -> int;

} // namespace linyaps_box::command
