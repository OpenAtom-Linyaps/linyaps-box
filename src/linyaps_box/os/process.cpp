// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/os/process.h"

#include "linyaps_box/os/details/ioctl_wrapper.h"
#include "linyaps_box/os/syscall_nr.h"
#include "linyaps_box/utils/utils.h"

#include <sys/prctl.h>
#include <sys/syscall.h>

#include <cassert>

#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace linyaps_box::os {

namespace {

auto prctl(int option,
           unsigned long arg2 = 0,
           unsigned long arg3 = 0,
           unsigned long arg4 = 0,
           unsigned long arg5 = 0) noexcept -> Result<int>
{
    auto ret = ::prctl(option, arg2, arg3, arg4, arg5);
    if (UNLIKELY(ret < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return ret;
}

auto send_to_fd(file_descriptor_ref pidfd, int signal) noexcept -> Result<void>
{
    const auto ret = ::syscall(nr_pidfd_send_signal, pidfd.get(), signal, nullptr, 0U);
    if (LIKELY(ret == 0)) {
        return { };
    }

    return unexpected{ make_error_code(errno) };
}

} // namespace

auto pidfd_open(pid_t pid) noexcept -> Result<os::file_descriptor>
{
    const auto fd = ::syscall(nr_pidfd_open, pid, 0);
    if (LIKELY(fd >= 0)) {
        return os::file_descriptor{ static_cast<int>(fd) };
    }

    return unexpected{ make_error_code(errno) };
}

auto pidfd_send_signal(file_descriptor_ref pidfd, signal_number signal) noexcept -> Result<void>
{
    return send_to_fd(pidfd, signal.native());
}

auto probe_process(file_descriptor_ref fd) noexcept -> Result<void>
{
    return send_to_fd(fd, 0);
}

wait_status::wait_status(int raw_status) noexcept
    : status(raw_status)
{
}

auto wait_status::native() const noexcept -> int
{
    return status;
}

auto wait_status::exited() const noexcept -> bool
{
    return WIFEXITED(status);
}

auto wait_status::signaled() const noexcept -> bool
{
    return WIFSIGNALED(status);
}

auto wait_status::exit_code() const noexcept -> std::optional<int>
{
    return WIFEXITED(status) ? std::optional{ WEXITSTATUS(status) } : std::nullopt;
}

auto wait_status::terminating_signal() const noexcept -> std::optional<signal_number>
{
    if (!WIFSIGNALED(status)) {
        return std::nullopt;
    }

    const auto signal = signal_number::from_native(WTERMSIG(status));
    assert(signal.has_value());

    if (UNLIKELY(!signal)) {
        return std::nullopt;
    }

    return *signal;
}

auto waitpid(pid_t pid, int options) noexcept -> Result<std::optional<wait_result>>
{
    int status{ 0 };
    while (true) {
        const auto result = ::waitpid(pid, &status, options);
        if (result > 0) {
            return wait_result{ result, wait_status{ status } };
        }

        if (result == 0) {
            return std::nullopt;
        }

        if (errno == EINTR) {
            continue;
        }

        return unexpected{ make_error_code(errno) };
    }
}

auto get_exit_code(wait_status status) noexcept -> Result<int>
{
    if (const auto code = status.exit_code()) {
        return *code;
    }

    if (const auto signal = status.terminating_signal()) {
        return 128 + signal->native();
    }

    return unexpected{ std::make_error_code(std::errc::invalid_argument) };
}

auto umask(std::filesystem::perms perm) noexcept -> Result<std::filesystem::perms>
{
    if (UNLIKELY(perm == std::filesystem::perms::unknown)) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const auto ret = ::umask(static_cast<mode_t>(perm & std::filesystem::perms::all));
    return std::filesystem::perms{ ret };
}

auto set_child_subreaper(bool enabled) noexcept -> Result<void>
{
    return prctl(PR_SET_CHILD_SUBREAPER, enabled ? 1 : 0).transform([](int) { });
}

auto set_keep_capabilities(bool enabled) noexcept -> Result<void>
{
    return prctl(PR_SET_KEEPCAPS, enabled ? 1 : 0).transform([](int) { });
}

auto probe_bounding_capability(long cap) noexcept -> Result<bool>
{
    if (UNLIKELY(cap < 0)) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    return prctl(PR_CAPBSET_READ, static_cast<unsigned long>(cap)).transform([](int ret) {
        return ret != 0;
    });
}

auto set_no_new_privileges(bool state) noexcept -> Result<void>
{
    return prctl(PR_SET_NO_NEW_PRIVS, state ? 1 : 0).transform([](int) { });
}

auto clear_ambient_capability_set() noexcept -> Result<void>
{
    return prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL).transform([](int) { });
}

auto add_ambient_capability(long cap) noexcept -> Result<void>
{
    return prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_RAISE, cap).transform([](int) { });
}

auto set_control_terminal(os::file_descriptor_ref fd) noexcept -> Result<void>
{
    return details::ioctl(fd.get(), TIOCSCTTY, 0).transform([](int) { });
}

auto probe_process(pid_t pid) noexcept -> Result<void>
{
    if (UNLIKELY(pid <= 0)) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    if (UNLIKELY(::kill(pid, 0) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

[[nodiscard]] auto kill_process(pid_t pid, signal_number signal) noexcept -> Result<void>
{
    const auto ret = ::kill(pid, signal.native());
    if (LIKELY(ret == 0)) {
        return { };
    }

    return unexpected{ make_error_code(errno) };
}

} // namespace linyaps_box::os
