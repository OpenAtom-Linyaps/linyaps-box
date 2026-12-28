// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/utils/result.h"
#include "linyaps_box/utils/span.h"
#include "linyaps_box/utils/utils.h"

#include <array>
#include <cassert>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <system_error>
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

template <typename T>
using chars_buffer = std::array<char, max_chars_v<T>>;

enum class decimal_parse_errc : std::uint8_t {
    empty,
    invalid_format,
    trailing_characters,
    out_of_range,
};

struct decimal_parse_error
{
    decimal_parse_errc kind;
    std::size_t offset;
};

constexpr auto format_as(decimal_parse_errc error) noexcept -> std::string_view
{
    switch (error) {
    case decimal_parse_errc::empty:
        return "empty input";
    case decimal_parse_errc::invalid_format:
        return "invalid decimal format";
    case decimal_parse_errc::trailing_characters:
        return "trailing characters";
    case decimal_parse_errc::out_of_range:
        return "decimal value out of range";
    }

    return "unknown decimal parse error";
}

template <typename T>
[[nodiscard]] auto parse_decimal(std::string_view text) noexcept -> Result<T, decimal_parse_error>
{
    using value_type = std::remove_cv_t<T>;
    static_assert(std::is_integral_v<value_type>);
    static_assert(!std::is_same_v<value_type, bool>);

    if (UNLIKELY(text.empty())) {
        return unexpected{
            decimal_parse_error{ decimal_parse_errc::empty, 0 },
        };
    }

    T value;
    const auto *const end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    const auto offset = static_cast<std::size_t>(parsed.ptr - text.data());

    if (UNLIKELY(parsed.ec == std::errc::invalid_argument)) {
        return unexpected{
            decimal_parse_error{ decimal_parse_errc::invalid_format, offset },
        };
    }

    if (UNLIKELY(parsed.ec == std::errc::result_out_of_range)) {
        return unexpected{
            decimal_parse_error{ decimal_parse_errc::out_of_range, offset },
        };
    }

    if (UNLIKELY(parsed.ec != std::errc{ })) {
        return unexpected{
            decimal_parse_error{ decimal_parse_errc::invalid_format, offset },
        };
    }

    if (UNLIKELY(parsed.ptr != end)) {
        return unexpected{
            decimal_parse_error{ decimal_parse_errc::trailing_characters, offset },
        };
    }

    return value;
}

template <typename T, std::size_t Extent>
[[nodiscard]] auto write_decimal(span<char, Extent> buffer, T value) noexcept -> span<const char>
{
    using value_type = std::remove_cv_t<underlying_or_self_t<T>>;
    static_assert(std::is_integral_v<value_type>);
    static_assert(!std::is_same_v<value_type, bool>);
    static_assert(Extent != dynamic_extent, "write_decimal requires a fixed-extent buffer");
    static_assert(Extent >= max_chars_v<T>, "buffer is too small for the decimal representation");

    const auto result =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), static_cast<value_type>(value));
    assert(result.ec == std::errc{ });
    return {
        buffer.data(),
        static_cast<std::size_t>(result.ptr - buffer.data()),
    };
}

} // namespace linyaps_box::utils
