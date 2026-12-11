// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/command/common.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace linyaps_box::command {

struct run_command
{
    static constexpr std::string_view name = "run";
    static constexpr std::string_view description = "Create and immediately start a container";

    std::optional<std::filesystem::path> console_socket;
    std::filesystem::path bundle{ "." };
    std::filesystem::path config{ "config.json" };
    std::string ID;
    unsigned int preserve_fds{ 0 };

    auto configure(CLI::App &cmd) & -> void;

    auto validate() -> void { }

    [[nodiscard]] auto execute(const execution_options &execution) && -> int;
};

} // namespace linyaps_box::command
