// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/procfs/procfs.h"

#include "linyaps_box/infra/procfs/detail/lookup.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/format.h>
#include <linux/magic.h>

#include <algorithm>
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

auto procfs::lookup_self_file(const std::filesystem::path &relative,
                              os::sys::access_mode mode) const
  -> os::Result<std::optional<file_descriptor>>
{
    if (UNLIKELY(mode != os::sys::access_mode::read_only
                 && mode != os::sys::access_mode::write_only)) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    if (UNLIKELY(relative.is_absolute() || !relative.has_filename()
                 || relative.native().find('\0') != std::string::npos
                 || std::any_of(relative.begin(), relative.end(), [](const auto &part) {
                        return part == "." || part == "..";
                    }))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    detail::proc_lookup lookup{ *this, detail::fallback_policy::enosys_only };
    return detail::proc_lookup::self_pid(*this).and_then([&lookup, &relative, mode](pid_t pid) {
        return lookup.try_open(fmt::format("{}/{}", pid, relative.native()),
                               { open_flag::cloexec | open_flag::no_follow, mode });
    });
}

} // namespace linyaps_box::infra
