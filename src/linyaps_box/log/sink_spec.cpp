// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/log/sink_spec.h"

#include <string>
#include <string_view>

namespace linyaps_box::log {

auto sink_spec::parse(std::string_view text) -> std::optional<sink_spec>
{
    if (text.empty()) {
        return std::nullopt;
    }

    if (text == "stderr") {
        return sink_spec{ kind::stderr_, { } };
    }

    const auto idx = text.find(':');
    if (idx == std::string_view::npos) {
        return sink_spec{ kind::file, std::string{ text } };
    }

    const auto scheme = text.substr(0, idx);
    const auto content = text.substr(idx + 1);
    if (content.empty()) {
        return std::nullopt;
    }

    if (scheme == "file") {
        return sink_spec{ kind::file, std::string{ content } };
    }

    if (scheme == "syslog") {
        return sink_spec{ kind::syslog, std::string{ content } };
    }

#ifdef LINYAPS_BOX_ENABLE_SYSTEMD_INTEGRATION
    if (scheme == "journald") {
        return sink_spec{ kind::journald, std::string{ content } };
    }
#endif

    return std::nullopt;
}

} // namespace linyaps_box::log
