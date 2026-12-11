// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/command/list.h"

#include "linyaps_box/command/enum_option.h"
#include "linyaps_box/container_status.h"
#include "linyaps_box/runtime.h"
#include "linyaps_box/status_directory_manager.h"
#include "linyaps_box/utils/date.h"

#include <CLI/CLI.hpp>
#include <fmt/std.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace linyaps_box::command {

auto list_command::configure(CLI::App &cmd) & -> void
{
    cmd.add_option("-f,--format", output_format, "Specify the output format (table or json)")
      ->option_text("FORMAT")
      ->transform(enum_transformer<output_format_t>(false))
      ->default_str(std::string{ enum_name(output_format) });
}

auto list_command::execute(const execution_options &execution) const && -> int
{
    status_directory_manager mgr(execution.root);
    runtime_t runtime(std::move(mgr));

    const auto &containers = runtime.containers();

    std::vector<container_status> statuses;
    statuses.reserve(containers.size());
    for (const auto &[_, container] : containers) {
        statuses.emplace_back(container.status());
    }

    if (output_format == output_format_t::json) {
        auto j = nlohmann::json::array();
        auto *ptr = j.get_ptr<nlohmann::json::array_t *>();
        ptr->reserve(statuses.size());

        for (const auto &s : statuses) {
            const auto rs = query_runtime_status(s);
            j += to_oci_json(s, rs);
        }

        fmt::println("{}", j.dump(4));
        return 0;
    }

    int max_length = 4;
    for (const auto &s : statuses) {
        max_length = std::max(max_length, static_cast<int>(s.id.length()));
    }

    constexpr std::string_view format_style{ "{:<{}}  {:<8}  {:<8}  {:<40}  {:<31}  {}" };
    fmt::println(format_style,
                 "NAME",
                 max_length,
                 "PID",
                 "STATUS",
                 "BUNDLE PATH",
                 "CREATED",
                 "OWNER");

    std::array<char, 30> time_buf{ };
    for (const auto &s : statuses) {
        const auto rs = query_runtime_status(s);
        const auto len = utils::to_created_time(utils::span{ time_buf }, s.created);
        fmt::println(format_style,
                     s.id,
                     max_length,
                     s.pid,
                     to_string_view(rs),
                     s.bundle,
                     std::string_view{ time_buf.cbegin(), len },
                     s.owner);
    }

    return 0;
}

} // namespace linyaps_box::command
