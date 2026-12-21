// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/process_handle.h"

#include "linyaps_box/io/stream.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/os/process.h"
#include "linyaps_box/utils/integral.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/format.h>

#include <array>
#include <charconv>
#include <system_error>

namespace linyaps_box::infra {

namespace {

using os::make_error_code;

bool pidfd_supported{ true };

constexpr auto stat_buf_size = std::size_t{ 1024 };

auto read_stat_through(os::file_descriptor_ref proc_fd) noexcept -> os::Result<process_stat>
{
    using os::sys::access_mode;
    using os::sys::open_flag;
    using os::sys::open_option;

    auto stat_fd_ref =
      os::openat(proc_fd, "stat", open_option{ open_flag::cloexec, access_mode::read_only });
    if (UNLIKELY(!stat_fd_ref)) {
        return os::unexpected{ stat_fd_ref.error() };
    }
    const auto stat_fd = std::move(*stat_fd_ref);

    const auto buf = io::read_all(stat_fd, stat_buf_size);
    if (UNLIKELY(!buf)) {
        return os::unexpected{ buf.error() };
    }

    return parse_proc_stat(*buf);
}

} // namespace

auto process_handle::open(pid_t pid) -> os::Result<process_handle>
{
    using os::sys::access_mode;
    using os::sys::open_flag;
    using os::sys::open_option;

    if (UNLIKELY(pid < 0)) {
        return os::unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    utils::chars_buffer_t<pid_t> buf;
    auto [ptr, err] = std::to_chars(buf.begin(), buf.end(), pid);
    if (UNLIKELY(err != std::errc{ })) {
        return os::unexpected{ std::make_error_code(err) };
    }
    *ptr = 0;

    auto proc_fd = os::open(std::filesystem::path{ "/proc" } / std::string_view{ buf.data() },
                            open_option{ open_flag::cloexec, access_mode::path })
                     .transform_error([](const std::error_code &ec) {
                         return (ec == std::errc::no_such_file_or_directory)
                           ? std::make_error_code(std::errc::no_such_process)
                           : ec;
                     });

    if (UNLIKELY(!proc_fd)) {
        return os::unexpected{ proc_fd.error() };
    }

    std::optional<os::file_descriptor> pidfd;
    if (pidfd_supported) {
        auto ret = os::pidfd_open(pid);
        if (ret.has_value()) {
            pidfd = std::move(*ret);
        } else if (ret.error() == std::errc::function_not_supported) {
            pidfd_supported = false;
        }
    }

    return process_handle{ pid, std::move(*proc_fd), std::move(pidfd) };
}

auto process_handle::status() const noexcept -> os::Result<process_stat>
{
    if (UNLIKELY(!valid())) {
        return os::unexpected{ make_error_code(EBADF) };
    }

    return read_stat_through(proc_fd_.ref());
}

auto process_handle::send_signal(os::signal_number sig) noexcept -> os::Result<void>
{
    if (UNLIKELY(!valid())) {
        return os::unexpected{ make_error_code(EBADF) };
    }

    if (pidfd_.has_value()) {
        auto sent = os::pidfd_send_signal(pidfd_->ref(), sig);
        if (UNLIKELY(!sent)) {
            if (sent.error() == std::errc::no_such_process) {
                return { };
            }

            // No kill fallback on pidfd_send_signal failure.
            // ENOSYS is impossible in normal operation post-pidfd_open,
            // any error suggests a forced downgrade attack or dead process.
            // Falling back risks  signaling a recycled PID via TOCTOU.
            return os::unexpected{ sent.error() };
        }

        return { };
    }

    // re-check liveness through the pinned fd to narrow the TOCTOU window.
    // The O_PATH fd prevents PID recycling, so the only residual race is the process exiting
    // between this check and the signal
    auto st = read_stat_through(proc_fd_.ref());
    if (UNLIKELY(!st)) {
        return os::unexpected{ std::move(st).error() };
    }

    if (UNLIKELY(st->state == process_state::zombie || st->state == process_state::dead)) {
        return os::unexpected{ make_error_code(ESRCH) };
    }

    auto ret = os::kill_process(pid_, sig);
    if (LIKELY(ret.has_value())) {
        return { };
    }

    const auto &err = ret.error();
    if (err == std::errc::no_such_process) {
        return { };
    }

    return os::unexpected{ err };
}

} // namespace linyaps_box::infra
