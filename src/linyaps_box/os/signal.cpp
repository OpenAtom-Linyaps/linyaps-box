// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/os/signal.h"

#include "linyaps_box/utils/utils.h"

#include <fmt/format.h>

#include <array>
#include <cerrno>
#include <string_view>
#include <tuple>
#include <type_traits>

namespace linyaps_box::os {

namespace {

static_assert(sizeof(signal_number) == sizeof(int));
static_assert(std::is_trivially_copyable_v<signal_number>);
static_assert(!std::is_default_constructible_v<signal_number>);

struct named_signal_entry
{
    int value;
    std::string_view name;
};

constexpr auto named_signals = std::array{
    named_signal_entry{ SIGHUP, "SIGHUP" },       named_signal_entry{ SIGINT, "SIGINT" },
    named_signal_entry{ SIGQUIT, "SIGQUIT" },     named_signal_entry{ SIGILL, "SIGILL" },
    named_signal_entry{ SIGTRAP, "SIGTRAP" },     named_signal_entry{ SIGABRT, "SIGABRT" },
    named_signal_entry{ SIGBUS, "SIGBUS" },       named_signal_entry{ SIGFPE, "SIGFPE" },
    named_signal_entry{ SIGKILL, "SIGKILL" },     named_signal_entry{ SIGUSR1, "SIGUSR1" },
    named_signal_entry{ SIGSEGV, "SIGSEGV" },     named_signal_entry{ SIGUSR2, "SIGUSR2" },
    named_signal_entry{ SIGPIPE, "SIGPIPE" },     named_signal_entry{ SIGALRM, "SIGALRM" },
    named_signal_entry{ SIGTERM, "SIGTERM" },
// SIGSTKFLT is absent on some supported architectures, including MIPS.
#ifdef SIGSTKFLT
    named_signal_entry{ SIGSTKFLT, "SIGSTKFLT" },
#endif
    named_signal_entry{ SIGCHLD, "SIGCHLD" },     named_signal_entry{ SIGCONT, "SIGCONT" },
    named_signal_entry{ SIGSTOP, "SIGSTOP" },     named_signal_entry{ SIGTSTP, "SIGTSTP" },
    named_signal_entry{ SIGTTIN, "SIGTTIN" },     named_signal_entry{ SIGTTOU, "SIGTTOU" },
    named_signal_entry{ SIGURG, "SIGURG" },       named_signal_entry{ SIGXCPU, "SIGXCPU" },
    named_signal_entry{ SIGXFSZ, "SIGXFSZ" },     named_signal_entry{ SIGVTALRM, "SIGVTALRM" },
    named_signal_entry{ SIGPROF, "SIGPROF" },     named_signal_entry{ SIGWINCH, "SIGWINCH" },
    named_signal_entry{ SIGIO, "SIGIO" },         named_signal_entry{ SIGPWR, "SIGPWR" },
    named_signal_entry{ SIGSYS, "SIGSYS" },
};

[[nodiscard]] constexpr auto named_signal_name(int value) noexcept -> std::string_view
{
    for (const auto &entry : named_signals) {
        if (entry.value == value) {
            return entry.name;
        }
    }

    return { };
}

} // namespace

auto signal_number::from_native(int value) noexcept -> Result<signal_number>
{
    if (UNLIKELY(value <= 0 || value >= NSIG)) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    return signal_number{ value };
}

auto signal_number::from_name(std::string_view name) noexcept -> Result<signal_number>
{
    if (utils::equals_ignore_ascii_case(name.substr(0, 3), "SIG")) {
        name.remove_prefix(3);
    }

    for (const auto &entry : named_signals) {
        if (utils::equals_ignore_ascii_case(entry.name.substr(3), name)) {
            return signal_number{ entry.value };
        }
    }

    return unexpected{ std::make_error_code(std::errc::invalid_argument) };
}

auto signal_number::name() const noexcept -> std::string_view
{
    return named_signal_name(value_);
}

auto signal_number::is_real_time() const noexcept -> bool
{
    return value_ >= SIGRTMIN && value_ <= SIGRTMAX;
}

signal_set::signal_set() noexcept
{
    std::ignore = ::sigemptyset(&set_);
}

auto signal_set::full() noexcept -> signal_set
{
    signal_set result;
    std::ignore = ::sigfillset(&result.set_);
    return result;
}

auto signal_set::add(signal_number signal) noexcept -> Result<void>
{
    if (UNLIKELY(::sigaddset(&set_, signal.native()) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto signal_set::remove(signal_number signal) noexcept -> Result<void>
{
    if (UNLIKELY(::sigdelset(&set_, signal.native()) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto signal_set::contains(signal_number signal) const noexcept -> bool
{
    return ::sigismember(&set_, signal.native()) == 1;
}

auto signal_set::native() const noexcept -> const sigset_t &
{
    return set_;
}

signal_action::signal_action() noexcept
{
    action_.sa_handler = SIG_DFL;
    std::ignore = ::sigemptyset(&action_.sa_mask);
}

signal_action::signal_action(signal_handler fn) noexcept
    : signal_action()
{
    action_.sa_handler = fn;
}

signal_action::signal_action(const struct sigaction &value) noexcept
    : action_(value)
{
}

auto signal_action::native() const noexcept -> const struct sigaction &
{
    return action_;
}

auto update_signal_mask(sys::signal_mask_operation operation, const signal_set &mask) noexcept
  -> Result<void>
{
    if (UNLIKELY(::sigprocmask(static_cast<int>(operation), &mask.native(), nullptr) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto exchange_signal_action(signal_number signal, const signal_action &action) noexcept
  -> Result<signal_action>
{
    struct sigaction previous{ };
    if (UNLIKELY(::sigaction(signal.native(), &action.native(), &previous) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return signal_action{ previous };
}

auto create_signalfd(const signal_set &mask, utils::bitflags<sys::signalfd_flag> flags) noexcept
  -> Result<file_descriptor>
{
    const auto fd = ::signalfd(-1, &mask.native(), static_cast<int>(flags.to_raw()));
    if (UNLIKELY(fd < 0)) {
        return unexpected{ make_error_code(errno) };
    }
    return file_descriptor{ fd };
}

} // namespace linyaps_box::os

auto fmt::formatter<linyaps_box::os::signal_number>::format(
  const linyaps_box::os::signal_number &signal, fmt::format_context &ctx) const
  -> fmt::format_context::iterator
{
    if (const auto name = signal.name(); !name.empty()) {
        return fmt::format_to(ctx.out(), "{}({})", name, signal.native());
    }

    if (signal.is_real_time()) {
        return fmt::format_to(ctx.out(),
                              "SIGRTMIN+{}({})",
                              signal.native() - SIGRTMIN,
                              signal.native());
    }

    return fmt::format_to(ctx.out(), "signal({})", signal.native());
}
