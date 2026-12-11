// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/signal.h"

#include <optional>
#include <string_view>

#include <sys/types.h>

namespace linyaps_box::command {

struct user_spec
{
    uid_t uid{ };
    gid_t gid{ };
};

[[nodiscard]] auto parse_signal(std::string_view text) noexcept -> std::optional<os::signal_number>;

[[nodiscard]] auto parse_user(std::string_view text) noexcept -> std::optional<user_spec>;

} // namespace linyaps_box::command
