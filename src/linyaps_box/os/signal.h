// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/file_describer.h"
#include "linyaps_box/os/result.h"
#include "linyaps_box/utils/enum_traits.h"

#include <fmt/format.h>
#include <sys/signalfd.h>

#include <csignal> // IWYU pragma: keep
#include <cstdint>
#include <string_view>

namespace linyaps_box::os {

namespace sys {

enum class signal_mask_operation : std::uint8_t {
    block = SIG_BLOCK,
    unblock = SIG_UNBLOCK,
    replace = SIG_SETMASK,
};
LINYAPS_REGISTER_ENUM_TABLE(signal_mask_operation,
                            3,
                            { signal_mask_operation::block, "SIG_BLOCK" },
                            { signal_mask_operation::unblock, "SIG_UNBLOCK" },
                            { signal_mask_operation::replace, "SIG_SETMASK" })

enum class signalfd_flag : unsigned int {
    cloexec = SFD_CLOEXEC,
    nonblock = SFD_NONBLOCK,
};
LINYAPS_ENABLE_BITMASK_ENUM(signalfd_flag)
LINYAPS_REGISTER_ENUM_TABLE(signalfd_flag,
                            2,
                            { signalfd_flag::cloexec, "SFD_CLOEXEC" },
                            { signalfd_flag::nonblock, "SFD_NONBLOCK" })

} // namespace sys

class signal_number
{
public:
    static const signal_number child;
    static const signal_number kill;
    static const signal_number stop;
    static const signal_number term;
    static const signal_number usr1;
    static const signal_number winch;

    [[nodiscard]] static auto from_native(int value) noexcept -> Result<signal_number>;

    // Standard name with optional "SIG" prefix, ignoring ASCII case.
    [[nodiscard]] static auto from_name(std::string_view name) noexcept -> Result<signal_number>;

    [[nodiscard]] constexpr auto native() const noexcept -> int { return value_; }

    [[nodiscard]] auto name() const noexcept -> std::string_view;

    [[nodiscard]] auto is_real_time() const noexcept -> bool;

    constexpr auto operator==(signal_number other) const noexcept -> bool
    {
        return value_ == other.value_;
    }

    constexpr auto operator!=(signal_number other) const noexcept -> bool
    {
        return !(*this == other);
    }

private:
    explicit constexpr signal_number(int value) noexcept
        : value_(value)
    {
    }

    int value_;
};

inline constexpr signal_number signal_number::child{ SIGCHLD };
inline constexpr signal_number signal_number::kill{ SIGKILL };
inline constexpr signal_number signal_number::stop{ SIGSTOP };
inline constexpr signal_number signal_number::term{ SIGTERM };
inline constexpr signal_number signal_number::usr1{ SIGUSR1 };
inline constexpr signal_number signal_number::winch{ SIGWINCH };

class signal_set
{
public:
    signal_set() noexcept;

    [[nodiscard]] static auto full() noexcept -> signal_set;

    [[nodiscard]] auto add(signal_number signal) noexcept -> Result<void>;

    [[nodiscard]] auto remove(signal_number signal) noexcept -> Result<void>;

    [[nodiscard]] auto contains(signal_number signal) const noexcept -> bool;

    [[nodiscard]] auto native() const noexcept -> const sigset_t &;

private:
    sigset_t set_{ };
};

using signal_handler = void (*)(int);

class signal_action
{
public:
    signal_action() noexcept;

    explicit signal_action(signal_handler fn) noexcept;

    [[nodiscard]] auto native() const noexcept -> const struct sigaction &;

private:
    friend auto exchange_signal_action(signal_number signal, const signal_action &action) noexcept
      -> Result<signal_action>;

    explicit signal_action(const struct sigaction &value) noexcept;

    struct sigaction action_{ };
};

[[nodiscard]] auto update_signal_mask(sys::signal_mask_operation operation,
                                      const signal_set &mask) noexcept -> Result<void>;

[[nodiscard]] auto exchange_signal_action(signal_number signal,
                                          const signal_action &action) noexcept
  -> Result<signal_action>;

[[nodiscard]] auto create_signalfd(const signal_set &mask,
                                   utils::bitflags<sys::signalfd_flag> flags) noexcept
  -> Result<file_descriptor>;

} // namespace linyaps_box::os

namespace fmt {

template <>
struct formatter<linyaps_box::os::signal_number>
{
    constexpr auto parse(fmt::format_parse_context &ctx) { return ctx.begin(); }

    auto format(const linyaps_box::os::signal_number &signal, fmt::format_context &ctx) const
      -> fmt::format_context::iterator;
};

} // namespace fmt
