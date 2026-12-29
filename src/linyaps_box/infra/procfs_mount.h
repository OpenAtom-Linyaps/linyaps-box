// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/fs.h"

#include <utility>

#include <sys/types.h>

namespace linyaps_box::infra {

namespace detail {
class descriptor_access;
} // namespace detail

class procfs_mount
{
public:
    [[nodiscard]] static auto open() -> os::Result<procfs_mount>;
    [[nodiscard]] auto duplicate() const -> os::Result<procfs_mount>;

private:
    friend class detail::descriptor_access;

    [[nodiscard]] auto self_pid() const -> os::Result<pid_t>;
    [[nodiscard]] auto open_self_fd_directory() const -> os::Result<os::dir_fd>;

    explicit procfs_mount(os::dir_fd root) noexcept
        : root_(std::move(root))
    {
    }

    [[nodiscard]] static auto capture(os::file_descriptor fd) -> os::Result<procfs_mount>;

    os::dir_fd root_;
};

} // namespace linyaps_box::infra
