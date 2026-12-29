// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/procfs/procfs.h"

#include "linyaps_box/infra/procfs/detail/lookup.h"
#include "linyaps_box/utils/utils.h"

#include <linux/magic.h>

#include <system_error>
#include <utility>

namespace linyaps_box::infra {

using os::dir_fd;
using os::file_descriptor;
using os::unexpected;
using os::sys::open_flag;

auto procfs::open() -> os::Result<procfs>
{
    constexpr os::sys::open_option directory{ open_flag::cloexec | open_flag::no_follow
                                                | open_flag::directory,
                                              os::sys::access_mode::path };
    return os::open("/proc", directory).and_then(capture);
}

auto procfs::capture(file_descriptor fd) -> os::Result<procfs>
{
    const auto fs = os::fstatfs(fd);
    if (UNLIKELY(!fs)) {
        return unexpected{ fs.error() };
    }

    const auto st = os::fstat(fd);
    if (UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    if (UNLIKELY(fs->f_type != PROC_SUPER_MAGIC || st->st_ino != 1 || !S_ISDIR(st->st_mode))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    procfs mount{ dir_fd{ std::move(fd) } };
    if (auto pid = detail::proc_lookup::self_pid(mount); UNLIKELY(!pid)) {
        return unexpected{ pid.error() };
    }

    return mount;
}

auto procfs::duplicate() const -> os::Result<procfs>
{
    return os::fcntl_dupfd_cloexec(root_.ref(), 0).transform([](file_descriptor fd) {
        return procfs{ dir_fd{ std::move(fd) } };
    });
}

} // namespace linyaps_box::infra
