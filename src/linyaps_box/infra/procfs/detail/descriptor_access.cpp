// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/procfs/detail/descriptor_access.h"

#include "linyaps_box/infra/procfs/detail/lookup.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/format.h>

#include <system_error>
#include <utility>

namespace linyaps_box::infra::detail {

using os::dir_fd;
using os::file_descriptor;
using os::file_descriptor_ref;
using os::unexpected;
using os::sys::access_mode;
using os::sys::open_flag;
using os::sys::open_option;

auto descriptor_access::open(const procfs &proc) -> os::Result<descriptor_access>
{
    return proc_lookup::self_pid(proc).and_then([&proc](pid_t owner) {
        return proc_lookup::open_self_fd_directory(proc).transform([&proc, owner](dir_fd dir) {
            return descriptor_access{ proc, std::move(dir), owner };
        });
    });
}

auto descriptor_access::check_identity() const -> os::Result<void>
{
    if (UNLIKELY(!dir_.valid())) {
        return unexpected{ std::make_error_code(std::errc::bad_file_descriptor) };
    }

    const auto current = proc_lookup::self_pid(proc_);
    if (UNLIKELY(!current)) {
        return unexpected{ current.error() };
    }

    if (UNLIKELY(*current != owner_)) {
        return unexpected{ std::make_error_code(std::errc::bad_file_descriptor) };
    }

    return { };
}

auto descriptor_access::fd_path(file_descriptor_ref fd) const -> os::Result<std::filesystem::path>
{
    if (auto identity = check_identity(); UNLIKELY(!identity)) {
        return unexpected{ identity.error() };
    }

    auto link = os::readlinkat(dir_, fmt::format("{}", fd));
    if (UNLIKELY(!link)) {
        return unexpected{ link.error() };
    }

    if (UNLIKELY(link->empty())) {
        return unexpected{ std::make_error_code(std::errc::state_not_recoverable) };
    }

    return std::filesystem::path{ std::move(*link) };
}

auto descriptor_access::reopen_fd(file_descriptor_ref fd, open_option opt) const
  -> os::Result<file_descriptor>
{
    if (auto identity = check_identity(); UNLIKELY(!identity)) {
        return unexpected{ identity.error() };
    }

    const auto flags = opt.flags();
    if (UNLIKELY(opt.acc_mode() == access_mode::path
                 || flags.intersects(open_flag::create | open_flag::exclusive)
                 || flags.contains(open_flag::tmpfile))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const auto st = os::fstat(fd);
    if (UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    if (UNLIKELY(S_ISLNK(st->st_mode))) {
        return unexpected{ std::make_error_code(flags.contains(open_flag::directory)
                                                  ? std::errc::not_a_directory
                                                  : std::errc::too_many_symbolic_link_levels) };
    }

    const open_option reopen{ (flags & ~open_flag::no_follow) | open_flag::cloexec
                                | open_flag::no_ctty,
                              opt.acc_mode() };
    return os::openat(dir_, fmt::format("{}", fd), reopen);
}

} // namespace linyaps_box::infra::detail
