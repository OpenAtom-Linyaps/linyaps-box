// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/result.h"
#include "linyaps_box/utils/utils.h"

#include <cstdint>
#include <string_view>

namespace linyaps_box::infra {

enum class process_state : std::uint8_t {
    running,      // R
    sleeping,     // S
    disk_sleep,   // D
    stopped,      // T
    tracing_stop, // t
    dead,         // X
    zombie,       // Z
    parked,       // P
    idle,         // I
    unknown,
};

constexpr auto format_as(process_state s) noexcept -> std::string_view
{
    using namespace std::string_view_literals;
    switch (s) {
    case process_state::running:
        return "running"sv;
    case process_state::sleeping:
        return "sleeping"sv;
    case process_state::disk_sleep:
        return "disk_sleep"sv;
    case process_state::stopped:
        return "stopped"sv;
    case process_state::tracing_stop:
        return "tracing_stop"sv;
    case process_state::dead:
        return "dead"sv;
    case process_state::zombie:
        return "zombie"sv;
    case process_state::parked:
        return "parked"sv;
    case process_state::idle:
        return "idle"sv;
    case process_state::unknown:
        return "unknown"sv;
    }

    utils::unreachable("unknown process_state");
}

struct process_stat
{
    process_state state{ process_state::unknown };
    std::uint64_t start_time{ 0 };

    friend constexpr auto operator==(const process_stat &a, const process_stat &b) noexcept -> bool
    {
        return a.state == b.state && a.start_time == b.start_time;
    }

    friend constexpr auto operator!=(const process_stat &a, const process_stat &b) noexcept -> bool
    {
        return !(a == b);
    }
};

// Parses one line of /proc/<pid>/stat (format documented in proc(5), fields 3 and 22).
[[nodiscard]] auto parse_proc_stat(std::string_view line) noexcept -> os::Result<process_stat>;

} // namespace linyaps_box::infra
