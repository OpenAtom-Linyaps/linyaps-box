// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/command/common.h"
#include "linyaps_box/command/parsers.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace linyaps_box::command {

struct exec_command
{
    static constexpr std::string_view name = "exec";
    static constexpr std::string_view description = "Exec a command in a running container";

    std::optional<std::filesystem::path> console_socket;
    std::optional<std::filesystem::path> process_file;
    std::optional<std::filesystem::path> cwd;
    std::optional<std::vector<std::string>> caps;
    std::string ID;
    std::vector<std::string> envs;
    std::vector<std::string> command;
    std::optional<user_spec> user;
    unsigned int preserve_fds{ 0 };
    bool no_new_privs{ false };
    bool tty{ false };

    auto configure(CLI::App &cmd) & -> void;

    auto validate() -> void { }

    [[nodiscard]] auto execute(const execution_options &execution) && -> int;
};

} // namespace linyaps_box::command
