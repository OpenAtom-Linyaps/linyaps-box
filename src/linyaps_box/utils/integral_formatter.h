// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/utils/integral.h"

#include <fmt/format.h>

template <>
struct fmt::formatter<linyaps_box::utils::decimal_parse_error>
{
    constexpr auto parse(fmt::format_parse_context &ctx) { return ctx.begin(); }

    template <typename FormatContext>
    auto format(const linyaps_box::utils::decimal_parse_error &error, FormatContext &ctx) const
    {
        return fmt::format_to(ctx.out(), "{} at offset {}", error.kind, error.offset);
    }
};
