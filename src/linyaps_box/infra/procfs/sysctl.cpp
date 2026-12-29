// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/procfs/sysctl.h"

#include "linyaps_box/infra/procfs/detail/lookup.h"
#include "linyaps_box/io/stream.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/os/result.h"

#include <stdexcept>
#include <string_view>

namespace linyaps_box::infra {

namespace {

using os::sys::open_flag;

constexpr auto sysctl_read_fallback = detail::fallback_policy::probe_eperm;
constexpr os::sys::open_option read_only{ open_flag::cloexec | open_flag::no_follow,
                                          os::sys::access_mode::read_only };

constexpr std::string_view protected_symlinks_disabled = "0";
constexpr std::string_view protected_symlinks_enabled = "1";

auto parse_protected_symlinks(std::string_view line) -> bool
{
    if (!line.empty() && line.back() == '\n') {
        line.remove_suffix(1);
        if (line == protected_symlinks_enabled) {
            return true;
        }

        if (line == protected_symlinks_disabled) {
            return false;
        }
    }

    throw std::runtime_error("unexpected format for fs.protected_symlinks");
}

} // namespace

auto sysctl::protected_symlinks() const -> bool
{
    detail::proc_lookup lookup{ proc_, sysctl_read_fallback };
    const auto fd = os::throw_if_error(lookup.open("sys/fs/protected_symlinks", read_only),
                                       "open fs.protected_symlinks");
    return os::throw_if_error(io::read_all(fd.ref(), 2).transform(parse_protected_symlinks),
                              "read fs.protected_symlinks");
}

} // namespace linyaps_box::infra
