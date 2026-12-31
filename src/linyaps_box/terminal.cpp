// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/terminal.h"

#include "linyaps_box/log/macro.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/os/process.h"
#include "linyaps_box/os/pty.h"
#include "linyaps_box/os/termios.h"

#include <unistd.h>

// for NAME_MAX
#include <climits> // IWYU pragma: keep

namespace linyaps_box {

auto create_pty_pair() -> pty_data
{
    // let the container process control the terminal instead of OCI Runtime
    auto master = linyaps_box::os::throw_if_error(linyaps_box::os::open(
      "/dev/ptmx",
      { linyaps_box::os::sys::open_flag::cloexec | linyaps_box::os::sys::open_flag::no_ctty,
        linyaps_box::os::sys::access_mode::read_write }));

    constexpr auto max_len = std::string_view::traits_type::length("/dev/pts/") + NAME_MAX + 1;
    std::array<char, max_len> buf; // NOLINT
    const auto name = os::throw_if_error(os::ptsname(master, buf), "failed to get pty path");
    os::throw_if_error(os::unlockpt(master), "failed to unlock pty");

    auto pts = std::filesystem::path{ name };
    auto slave = linyaps_box::os::throw_if_error(linyaps_box::os::open(
      pts,
      { linyaps_box::os::sys::open_flag::cloexec, linyaps_box::os::sys::access_mode::read_write }));

    return {
        terminal_slave{ std::move(slave) },
        std::move(pts),
        terminal_master{ std::move(master) },
    };
}

auto terminal_master::resize(struct winsize size) const -> void
{
    os::throw_if_error(os::tcsetwinsize(fd, size), "failed to resize terminal");
}

auto terminal_slave::setup_stdio() -> void
{
    LINYAPS_BOX_LOG_DEBUG("Setup stdio");
    os::throw_if_error(os::dup3(slave_, os::file_descriptor_ref::borrow(STDIN_FILENO)));
    os::throw_if_error(os::dup3(slave_, os::file_descriptor_ref::borrow(STDOUT_FILENO)));
    os::throw_if_error(os::dup3(slave_, os::file_descriptor_ref::borrow(STDERR_FILENO)));
    std::ignore = os::set_control_terminal(slave_);
}

auto terminal_slave::set_size(struct winsize size) -> void
{
    if (size.ws_col == 0 || size.ws_row == 0) {
        const auto default_tty = linyaps_box::os::throw_if_error(
          linyaps_box::os::open("/dev/tty",
                                { linyaps_box::os::sys::open_flag::cloexec,
                                  linyaps_box::os::sys::access_mode::read_write }));
        size = os::throw_if_error(os::tcgetwinsize(default_tty));
    }

    os::throw_if_error(os::tcsetwinsize(slave_, size));
}

auto host_terminal::window_size() const -> winsize
{
    return os::throw_if_error(os::tcgetwinsize(fd), "read host terminal size");
}

auto host_terminal::enable_raw_mode() -> void
{
    if (original_termios) {
        return;
    }

    const auto original = os::throw_if_error(os::tcgetattr(fd), "read host termios");
    auto raw = original;
    ::cfmakeraw(&raw);
    os::throw_if_error(os::tcsetattr(fd, os::sys::optional_action::now, raw),
                       "enable raw mode on host terminal");
    original_termios = original;
}

host_terminal::~host_terminal() noexcept
{
    if (!original_termios) {
        return;
    }

    const auto restored = os::tcsetattr(fd, os::sys::optional_action::now, *original_termios);
    if (UNLIKELY(!restored)) {
        LINYAPS_BOX_LOG_ERROR_ERRNO(restored.error().value(), "failed to restore host termios");
    }
}

} // namespace linyaps_box
