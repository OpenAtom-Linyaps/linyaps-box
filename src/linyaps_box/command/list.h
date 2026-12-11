// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/command/common.h"
#include "linyaps_box/utils/enum_traits.h"

#include <cstdint>
#include <string_view>

namespace linyaps_box::command {

struct list_command
{
    static constexpr std::string_view name = "list";
    static constexpr std::string_view description = "List known containers";

    enum class output_format_t : std::uint8_t { table, json };

    output_format_t output_format{ output_format_t::table };

    auto configure(CLI::App &cmd) & -> void;

    auto validate() -> void { }

    [[nodiscard]] auto execute(const execution_options &execution) const && -> int;
};

LINYAPS_REGISTER_ENUM_TABLE(list_command::output_format_t,
                            2,
                            { list_command::output_format_t::json, "json" },
                            { list_command::output_format_t::table, "table" })

} // namespace linyaps_box::command
