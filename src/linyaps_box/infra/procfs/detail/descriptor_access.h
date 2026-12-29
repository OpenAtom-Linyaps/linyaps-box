// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/infra/procfs/procfs.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/os/result.h"

#include <filesystem>
#include <utility>

#include <sys/types.h>

namespace linyaps_box::infra::detail {

class descriptor_access
{
public:
    // The returned object borrows proc. Keep proc alive and unmoved for its lifetime.
    [[nodiscard]] static auto open(const procfs &proc) -> os::Result<descriptor_access>;
    static auto open(const procfs &&) -> os::Result<descriptor_access> = delete;

    [[nodiscard]] auto fd_path(os::file_descriptor_ref fd) const
      -> os::Result<std::filesystem::path>;

    [[nodiscard]] auto reopen_fd(os::file_descriptor_ref fd, os::sys::open_option opt) const
      -> os::Result<os::file_descriptor>;

private:
    descriptor_access(const procfs &proc, os::dir_fd dir, pid_t owner) noexcept
        : proc_(proc)
        , dir_(std::move(dir))
        , owner_(owner)
    {
    }

    [[nodiscard]] auto check_identity() const -> os::Result<void>;

    const procfs &proc_;
    os::dir_fd dir_;
    pid_t owner_;
};

} // namespace linyaps_box::infra::detail
