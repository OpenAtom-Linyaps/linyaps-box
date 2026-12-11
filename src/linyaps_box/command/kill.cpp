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
    cmd.add_option("CONTAINER", container, "The container ID")->required();

    const auto set_signal = [this](const CLI::results_t &results) {
        if (UNLIKELY(results.size() != 1)) {
            throw CLI::ValidationError("SIGNAL", "expected exactly one signal");
        }

        const auto parsed_signal = linyaps_box::command::parse_signal(results.front());
        if (UNLIKELY(!parsed_signal)) {
            throw CLI::ValidationError("SIGNAL", "invalid signal: " + results.front());
        }

        signal = *parsed_signal;
        return true;
    };

    cmd.add_option("SIGNAL", set_signal, "Signal to send")->type_name("SIGNAL");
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
