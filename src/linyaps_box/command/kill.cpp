// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/command/kill.h"

#include "linyaps_box/command/parsers.h"
#include "linyaps_box/runtime.h"
#include "linyaps_box/status_directory_manager.h"
#include "linyaps_box/utils/utils.h"

#include <CLI/CLI.hpp>

namespace linyaps_box::command {

auto kill_command::configure(CLI::App &cmd) & -> void
{
    cmd.add_option("CONTAINER", container, "The container name")->required();
    cmd.add_option("SIGNAL", signal_text, "Signal to send (default: TERM)")->type_name("SIGNAL");
}

auto kill_command::validate() -> void
{
    const auto parsed_signal = linyaps_box::command::parse_signal(signal_text);
    if (UNLIKELY(!parsed_signal)) {
        throw CLI::ValidationError("SIGNAL", "invalid signal: " + signal_text);
    }

    signal = *parsed_signal;
}

auto kill_command::execute(const execution_options &execution) const && -> int
{
    status_directory_manager mgr(execution.root);
    runtime_t runtime(std::move(mgr));
    const auto &containers = runtime.containers();
    for (const auto &[id, ref] : containers) {
        if (id != container) {
            continue;
        }

        ref.kill(signal);
        return 0;
    }

    throw std::runtime_error("container not found");
}

} // namespace linyaps_box::command
