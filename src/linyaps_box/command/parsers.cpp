// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/command/parsers.h"

#include "linyaps_box/utils/utils.h"

#include <array>
#include <charconv>
#include <optional>
#include <string_view>
#include <utility>

namespace {

namespace os = linyaps_box::os;

auto parse_decimal(std::string_view text) noexcept -> std::optional<int>
{
    if (text.empty() || text.front() < '0' || text.front() > '9') {
        return std::nullopt;
    }

    int value{ };
    const auto *begin = text.cbegin();
    const auto *end = text.cend();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc{ } || ptr != end) {
        return std::nullopt;
    }

    return value;
}

auto signal_from_native(int value) noexcept -> std::optional<os::signal_number>
{
    if (const auto signal = os::signal_number::from_native(value)) {
        return *signal;
    }

    return std::nullopt;
}

} // namespace

auto linyaps_box::command::parse_signal(std::string_view text) noexcept
  -> std::optional<os::signal_number>
{
    if (const auto number = parse_decimal(text)) {
        return signal_from_native(*number);
    }

    auto name = text;
    if (utils::equals_ignore_ascii_case(name.substr(0, 3), "SIG")) {
        name.remove_prefix(3);
    }

    static constexpr auto aliases = std::array{
        std::pair{ "CLD", SIGCHLD },
        std::pair{ "IOT", SIGABRT },
        std::pair{ "POLL", SIGIO },
        std::pair{ "UNUSED", SIGSYS },
    };

    for (const auto &alias : aliases) {
        if (utils::equals_ignore_ascii_case(name, alias.first)) {
            return signal_from_native(alias.second);
        }
    }

    if (utils::equals_ignore_ascii_case(name, "RTMIN")) {
        return signal_from_native(SIGRTMIN);
    }

    if (utils::equals_ignore_ascii_case(name, "RTMAX")) {
        return signal_from_native(SIGRTMAX);
    }

    if (name.size() > 6) {
        const auto from_min = utils::equals_ignore_ascii_case(name.substr(0, 6), "RTMIN+");
        const auto from_max = utils::equals_ignore_ascii_case(name.substr(0, 6), "RTMAX-");

        if (from_min || from_max) {
            const auto offset = parse_decimal(name.substr(6));

            const auto minimum = SIGRTMIN;
            const auto maximum = SIGRTMAX;
            if (!offset || *offset > maximum - minimum) {
                return std::nullopt;
            }

            return signal_from_native(from_min ? minimum + *offset : maximum - *offset);
        }
    }

    if (const auto signal = os::signal_number::from_name(text)) {
        return *signal;
    }

    return std::nullopt;
}

auto linyaps_box::command::parse_user(std::string_view text) noexcept -> std::optional<user_spec>
{
    if (text.empty()) {
        return std::nullopt;
    }

    user_spec spec{ };
    const auto *const begin = text.cbegin();
    const auto *const end = text.cend();

    auto [uid_ptr, uid_ec] = std::from_chars(begin, end, spec.uid);
    if (uid_ec != std::errc{ }) {
        return std::nullopt;
    }

    if (uid_ptr == end) {
        spec.gid = spec.uid;
        return spec;
    }

    if (*uid_ptr != ':') {
        return std::nullopt;
    }

    ++uid_ptr;

    if (uid_ptr == end) {
        return std::nullopt;
    }

    auto [gid_ptr, gid_ec] = std::from_chars(uid_ptr, end, spec.gid);
    if (gid_ec != std::errc{ } || gid_ptr != end) {
        return std::nullopt;
    }

    return spec;
}
