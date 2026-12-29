// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/procfs/process.h"

#include "linyaps_box/utils/utils.h"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <system_error>

namespace linyaps_box::infra {

namespace {

auto to_process_state(char c) noexcept -> process_state
{
    switch (c) {
    case 'R':
        return process_state::running;
    case 'S':
        return process_state::sleeping;
    case 'D':
        return process_state::disk_sleep;
    case 'T':
        return process_state::stopped;
    case 't':
        return process_state::tracing_stop;
    case 'X':
        return process_state::dead;
    case 'Z':
        return process_state::zombie;
    case 'P':
        return process_state::parked;
    case 'I':
        return process_state::idle;
    default:
        return process_state::unknown;
    }
}

} // namespace

auto parse_proc_stat(std::string_view line) noexcept -> os::Result<process_stat>
{
    const auto last_paren = line.rfind(')');
    if (UNLIKELY(last_paren == std::string_view::npos)) {
        return os::unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const auto sub = line.substr(last_paren + 1);

    // Field 3: state — first non-space character after the closing paren.
    std::size_t pos{ 0 };
    while (pos < sub.size() && sub[pos] == ' ') {
        ++pos;
    }

    if (UNLIKELY(pos >= sub.size())) {
        return os::unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }
    const auto state = to_process_state(sub[pos]);

    // Field 22: starttime — skip 19 whitespace-separated tokens after state.
    std::size_t token_index{ 0 };
    std::size_t token_start{ std::string_view::npos };
    bool in_token{ false };

    for (std::size_t i = pos + 1; i < sub.size(); ++i) {
        const auto ch = sub[i];
        if (ch == ' ' || ch == '\n' || ch == '\t') {
            if (!in_token) {
                continue;
            }

            in_token = false;
            if (token_index != 19) {
                continue;
            }

            std::uint64_t start_time{ 0 };
            const auto [ptr, ec] =
              std::from_chars(sub.data() + token_start, sub.data() + i, start_time);
            if (UNLIKELY(ec != std::errc{ } || ptr != sub.data() + i)) {
                return os::unexpected{ std::make_error_code(std::errc::invalid_argument) };
            }

            return process_stat{ state, start_time };
        }

        if (!in_token) {
            in_token = true;
            ++token_index;

            if (token_index == 19) {
                token_start = i;
            }
        }
    }

    if (in_token && token_index == 19) {
        std::uint64_t start_time{ 0 };
        const auto [ptr, ec] =
          std::from_chars(sub.data() + token_start, sub.data() + sub.size(), start_time);
        if (ec != std::errc{ } || ptr != sub.data() + sub.size()) {
            return os::unexpected{ std::make_error_code(std::errc::invalid_argument) };
        }

        return process_stat{ state, start_time };
    }

    return os::unexpected{ std::make_error_code(std::errc::invalid_argument) };
}

} // namespace linyaps_box::infra
