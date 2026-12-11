// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace linyaps_box::log {

struct sink_spec
{
    enum class kind : std::uint8_t { stderr_, file, syslog, journald };

    kind type{ kind::stderr_ };
    std::string target;

    // Checks syntax without opening a file or connecting a logging backend.
    [[nodiscard]] static auto parse(std::string_view text) -> std::optional<sink_spec>;
};

} // namespace linyaps_box::log
