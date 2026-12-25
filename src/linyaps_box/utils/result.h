// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include <zeus/expected.hpp>

namespace linyaps_box::utils {

template <typename T, typename E>
using Result = zeus::expected<T, E>;

// Class template argument deduction for alias templates is only available in
// C++20. Keep a concrete wrapper so C++17 callers can write
// `unexpected{error}` without spelling the error type twice.
template <typename E>
class unexpected : public zeus::unexpected<E>
{
    using zeus::unexpected<E>::unexpected;
};

template <typename E>
unexpected(E) -> unexpected<E>;

} // namespace linyaps_box::utils
