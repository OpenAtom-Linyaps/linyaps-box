// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <limits>
#include <type_traits>

namespace linyaps_box::utils {

namespace detail {

template <typename T, bool = std::is_enum_v<T>>
struct underlying_or_self
{
    using type = T;
};

template <typename T>
struct underlying_or_self<T, true>
{
    using type = std::underlying_type_t<T>;
};

} // namespace detail

template <typename T>
using underlying_or_self_t = typename detail::underlying_or_self<T>::type;

template <typename T>
inline constexpr std::size_t max_chars_v = std::numeric_limits<underlying_or_self_t<T>>::digits10
  + (std::is_signed_v<underlying_or_self_t<T>> ? 2 : 1);

// No NUL is reserved, add it if a C string is needed.
template <typename T>
using chars_buffer_t = std::array<char, max_chars_v<T>>;

} // namespace linyaps_box::utils
