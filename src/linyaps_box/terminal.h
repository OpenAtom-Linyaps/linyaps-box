// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/file_describer.h"

#include <sys/ioctl.h>

#include <filesystem>
#include <optional>
#include <utility>

#include <termios.h>

namespace linyaps_box {

class terminal_master
{
public:
    explicit terminal_master(os::file_descriptor fd) noexcept
        : fd{ std::move(fd) }
    {
    }

    [[nodiscard]] auto fd_ref() const & noexcept -> os::file_descriptor_ref { return fd.ref(); }

    [[nodiscard]] auto fd_ref() const && = delete;

    auto resize(struct winsize size) const -> void;

private:
    os::file_descriptor fd;
};

class host_terminal
{
public:
    explicit host_terminal(os::file_descriptor fd) noexcept
        : fd{ std::move(fd) }
    {
    }

    ~host_terminal() noexcept;

    host_terminal(const host_terminal &) = delete;
    auto operator=(const host_terminal &) -> host_terminal & = delete;
    host_terminal(host_terminal &&) = delete;
    auto operator=(host_terminal &&) -> host_terminal & = delete;

    [[nodiscard]] auto window_size() const -> winsize;

    auto enable_raw_mode() -> void;

private:
    os::file_descriptor fd;
    std::optional<struct termios> original_termios;
};

class terminal_slave
{
public:
    explicit terminal_slave(os::file_descriptor slave)
        : slave_(std::move(slave)) { };

    auto setup_stdio() -> void;

    auto set_size(struct winsize size) -> void;

    [[nodiscard]] auto fd() const & -> os::file_descriptor_ref { return slave_.ref(); }

    [[nodiscard]] auto fd() const && = delete;

private:
    os::file_descriptor slave_;
};

struct pty_data
{
    terminal_slave slave;
    std::filesystem::path path;
    terminal_master master;
};

[[nodiscard]] auto create_pty_pair() -> pty_data;

} // namespace linyaps_box
