// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/command/common.h"
#include "linyaps_box/os/signal.h"

#include <string>
#include <string_view>

namespace linyaps_box::command {

struct kill_command
{
    static constexpr std::string_view name = "kill";
    static constexpr std::string_view description =
      "Send the specified signal to the container init process";

    std::string container;
    os::signal_number signal{ os::signal_number::term };

    auto configure(CLI::App &cmd) & -> void;

    auto validate() -> void;

    [[nodiscard]] auto execute(const execution_options &execution) const && -> int;

private:
    std::string signal_text{ "TERM" };
};

} // namespace linyaps_box::command
