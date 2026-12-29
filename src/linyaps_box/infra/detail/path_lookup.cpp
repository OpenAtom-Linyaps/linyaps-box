// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/detail/path_lookup.h"

#include "linyaps_box/utils/utils.h"

namespace linyaps_box::infra::detail {

namespace {

using os::at_base;
using os::file_descriptor;
using os::sys::access_mode;
using os::sys::open_flag;
using os::sys::open_how;
using os::sys::openat2_resolve;

constexpr os::sys::open_option probe_options{
    open_flag::cloexec | open_flag::directory | open_flag::no_follow, access_mode::path
};

bool openat2_unavailable{ false }; // NOLINT

auto probe_openat2() noexcept -> os::Result<file_descriptor>
{
    return os::openat2(at_base::cwd(),
                       "/",
                       { probe_options, std::filesystem::perms::none, openat2_resolve::none });
}

auto permits_denial(fallback_policy policy, std::error_code error) noexcept -> bool
{
    switch (policy) {
    case fallback_policy::enosys_only: {
        return false;
    }
    case fallback_policy::probe_eperm: {
        return error == std::errc::operation_not_permitted;
    }
    case fallback_policy::probe_permission: {
        return error == std::errc::operation_not_permitted || error == std::errc::permission_denied;
    }
    }

    utils::unreachable("unknown fallback policy");
}
} // namespace

auto try_kernel(const os::dir_fd &dir,
                const os::dir_fd &probe_root,
                const std::filesystem::path &path,
                const open_how &how,
                fallback_policy policy) noexcept -> lookup_attempt
{
    constexpr auto missing = std::errc::function_not_supported;
    if (openat2_unavailable) {
        return { os::unexpected{ std::make_error_code(missing) }, true };
    }

    auto entry = os::openat2(dir, path, how);
    if (entry) {
        return { std::move(entry), false };
    }

    const auto error = entry.error();
    if (error == missing) {
        const auto probe = probe_openat2();
        openat2_unavailable = !probe && probe.error() == missing;
        return { std::move(entry), openat2_unavailable };
    }

    if (!permits_denial(policy, error)) {
        return { std::move(entry), false };
    }

    const auto probe =
      os::openat2(probe_root, ".", { probe_options, std::filesystem::perms::none, how.resolve });
    return { std::move(entry), !probe && permits_denial(policy, probe.error()) };
}

auto try_kernel(const os::dir_fd &dir,
                const std::filesystem::path &path,
                const open_how &how,
                fallback_policy policy) noexcept -> lookup_attempt
{
    return try_kernel(dir, dir, path, how, policy);
}

auto pin_component(os::file_descriptor_ref parent,
                   const std::filesystem::path &name,
                   bool require_directory) noexcept -> os::Result<file_descriptor>
{
    const auto &part = name.native();
    if (UNLIKELY(part.empty() || part == ".." || part.find('/') != part.npos
                 || part.find('\0') != part.npos)) {
        return os::unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    auto flags = open_flag::cloexec | open_flag::no_follow;
    if (require_directory) {
        flags |= open_flag::directory;
    }

    return os::openat(parent, name, { flags, access_mode::path });
}

} // namespace linyaps_box::infra::detail
