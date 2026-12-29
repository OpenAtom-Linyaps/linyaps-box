// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/procfs_mount.h"

#include "linyaps_box/infra/detail/path_lookup.h"
#include "linyaps_box/io/stream.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/utils/integral.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/format.h>
#include <linux/magic.h>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace linyaps_box::infra {

namespace {
using detail::fallback_policy;
using detail::pin_component;
using detail::try_kernel;
using os::dir_fd;
using os::file_descriptor;
using os::file_descriptor_ref;
using os::unexpected;
using os::sys::access_mode;
using os::sys::open_flag;
using os::sys::open_option;

using os::sys::openat2_resolve;
using std::filesystem::path;

constexpr auto descriptor_fallback = fallback_policy::probe_eperm;
constexpr auto safe_flags = open_flag::cloexec | open_flag::no_follow;
constexpr open_option directory{ safe_flags | open_flag::directory, access_mode::path };

auto mount_id_from_statx(file_descriptor_ref fd) -> os::Result<std::optional<std::uint64_t>>
{
    const auto stat = os::statx(fd, "", os::sys::at_flag::empty_path, os::sys::statx_flag::mnt_id);
    if (UNLIKELY(!stat)) {
        return unexpected{ stat.error() };
    }

    return stat->mount_id();
}

auto regular_stat(file_descriptor_ref fd) -> os::Result<struct stat>
{
    auto st = os::fstat(fd);
    if (UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    if (UNLIKELY(!S_ISREG(st->st_mode))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    return st;
}

// The caller controls this procfs view, including fdinfo. Type checks
// reject some substitutions but cannot establish the provenance of a mount.
auto read_fdinfo(file_descriptor_ref root, file_descriptor_ref fd, pid_t self_pid)
  -> os::Result<std::string>
{
    const auto self = os::openat(root, fmt::format("{}", self_pid), directory);
    if (UNLIKELY(!self)) {
        return unexpected{ self.error() };
    }

    const auto info = os::openat(*self, "fdinfo", directory);
    if (UNLIKELY(!info)) {
        return unexpected{ info.error() };
    }

    constexpr open_option info_read{ safe_flags | open_flag::non_block | open_flag::no_ctty,
                                     access_mode::read_only };
    const auto file = os::openat(*info, fmt::format("{}", fd), info_read);
    if (UNLIKELY(!file)) {
        return unexpected{ file.error() };
    }

    const auto fs = os::fstatfs(*file);
    if (UNLIKELY(!fs)) {
        return unexpected{ fs.error() };
    }

    if (UNLIKELY(fs->f_type != PROC_SUPER_MAGIC)) {
        return unexpected{ std::make_error_code(std::errc::cross_device_link) };
    }

    if (auto st = regular_stat(*file); UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    constexpr std::size_t max_fdinfo_size = 512;
    std::string content(max_fdinfo_size, '\0');
    const auto size = io::read_to(file->ref(), utils::as_writable_bytes(utils::span{ content }));
    if (UNLIKELY(!size)) {
        return unexpected{ size.error() };
    }

    content.resize(*size);
    return content;
}

struct fdinfo
{
    std::int64_t pos;
    unsigned int flags;
    int mnt_id;
    std::optional<std::uint64_t> ino; // Added in Linux 5.14.
};

auto parse_fdinfo(std::string_view content) -> os::Result<fdinfo>
{
    const auto decimal_errc = [](utils::decimal_parse_error error) noexcept -> std::errc {
        return error.kind == utils::decimal_parse_errc::out_of_range
          ? std::errc::result_out_of_range
          : std::errc::invalid_argument;
    };

    enum class next_state : std::uint8_t {
        pos,
        flags,
        mnt_id,
        ino,
        done,
    };

    fdinfo info{ };
    auto expected = next_state::pos;

    while (!content.empty() && expected != next_state::done) {
        const auto end = content.find('\n');
        const auto line = end == std::string_view::npos ? content : content.substr(0, end);
        content.remove_prefix(end == std::string_view::npos ? content.size() : end + 1);

        const auto colon = line.find(':');
        if (UNLIKELY(colon == std::string_view::npos)) {
            return unexpected{ std::make_error_code(std::errc::protocol_error) };
        }

        const auto name = line.substr(0, colon);
        auto value = line.substr(colon + 1);
        while (!value.empty()
               && (value.front() == ' ' || value.front() == '\t' || value.front() == '\r')) {
            value.remove_prefix(1);
        }

        while (!value.empty()
               && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r')) {
            value.remove_suffix(1);
        }

        switch (expected) {
        case next_state::pos: {
            if (UNLIKELY(name != "pos")) {
                return unexpected{ std::make_error_code(std::errc::protocol_error) };
            }

            auto parsed = utils::parse_decimal<std::int64_t>(value);
            if (UNLIKELY(!parsed)) {
                return unexpected{ std::make_error_code(decimal_errc(parsed.error())) };
            }

            info.pos = *parsed;
            expected = next_state::flags;
        } break;
        case next_state::flags: {
            if (UNLIKELY(name != "flags")) {
                return unexpected{ std::make_error_code(std::errc::protocol_error) };
            }

            unsigned int parsed{ };
            const auto result = std::from_chars(value.cbegin(), value.cend(), parsed, 8);
            if (UNLIKELY(result.ec != std::errc{ })) {
                return unexpected{ std::make_error_code(result.ec) };
            }

            if (UNLIKELY(result.ptr != value.cend())) {
                return unexpected{ std::make_error_code(std::errc::invalid_argument) };
            }

            info.flags = parsed;
            expected = next_state::mnt_id;
        } break;
        case next_state::mnt_id: {
            if (UNLIKELY(name != "mnt_id")) {
                return unexpected{ std::make_error_code(std::errc::protocol_error) };
            }

            const auto parsed = utils::parse_decimal<int>(value);
            if (UNLIKELY(!parsed)) {
                return unexpected{ std::make_error_code(decimal_errc(parsed.error())) };
            }

            if (UNLIKELY(*parsed < 0)) {
                return unexpected{ std::make_error_code(std::errc::result_out_of_range) };
            }

            info.mnt_id = *parsed;
            expected = next_state::ino;
        } break;
        case next_state::ino: {
            // The inode field was added in Linux 5.14. Older kernels proceed
            // directly to optional fd-specific fields after mnt_id.
            if (name == "ino") {
                const auto parsed = utils::parse_decimal<std::uint64_t>(value);
                if (UNLIKELY(!parsed)) {
                    return unexpected{ std::make_error_code(decimal_errc(parsed.error())) };
                }

                info.ino = *parsed;
            }

            expected = next_state::done;
        } break;
        case next_state::done: {
        } break;
        }
    }

    // Reaching `ino` means all mandatory fields were seen; `ino` itself is
    // optional on pre-5.14 kernels.
    if (UNLIKELY(expected != next_state::ino && expected != next_state::done)) {
        return unexpected{ std::make_error_code(std::errc::protocol_error) };
    }

    return info;
}

auto mount_id_from_fdinfo(file_descriptor_ref root, file_descriptor_ref fd, pid_t self)
  -> os::Result<std::uint64_t>
{
    const auto content = read_fdinfo(root, fd, self);
    if (UNLIKELY(!content)) {
        return unexpected{ content.error() };
    }

    const auto info = parse_fdinfo(*content);
    if (UNLIKELY(!info)) {
        return unexpected{ info.error() };
    }

    const auto st = os::fstat(fd);
    if (UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    // fdinfo gained the inode number in Linux 5.14, verify it whenever present
    // and tolerate its absence on older kernels.
    if (UNLIKELY(info->ino && *info->ino != static_cast<std::uint64_t>(st->st_ino))) {
        return unexpected{ std::make_error_code(std::errc::state_not_recoverable) };
    }

    return static_cast<std::uint64_t>(info->mnt_id);
}

auto read_self_pid(file_descriptor_ref root) -> os::Result<pid_t>
{
    const auto self = os::readlinkat(root, "self");
    if (UNLIKELY(!self)) {
        return unexpected{ self.error() };
    }

    const auto pid = utils::parse_decimal<std::uint64_t>(*self);
    if (UNLIKELY(!pid || *pid == 0
                 || *pid > static_cast<std::uint64_t>(std::numeric_limits<pid_t>::max()))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    return static_cast<pid_t>(*pid);
}

struct legacy_lookup
{
    enum class source : std::uint8_t { statx, fdinfo };

    file_descriptor_ref root;
    pid_t self;
    source backend;
    std::uint64_t mount_id;

    static auto start(file_descriptor_ref root) -> os::Result<legacy_lookup>
    {
        const auto pid = read_self_pid(root);
        if (UNLIKELY(!pid)) {
            return unexpected{ pid.error() };
        }

        const auto id = mount_id_from_statx(root);
        if (id && *id) {
            return legacy_lookup{ root, *pid, source::statx, **id };
        }

        if (!id && id.error() != std::errc::function_not_supported) {
            return unexpected{ id.error() };
        }

        return mount_id_from_fdinfo(root, root, *pid).transform([&](std::uint64_t value) {
            return legacy_lookup{ root, *pid, source::fdinfo, value };
        });
    }

    [[nodiscard]] auto read_mount_id(file_descriptor_ref fd) const -> os::Result<std::uint64_t>
    {
        if (backend == source::fdinfo) {
            return mount_id_from_fdinfo(root, fd, self);
        }

        const auto id = mount_id_from_statx(fd);
        if (UNLIKELY(!id)) {
            return unexpected{ id.error() };
        }

        if (UNLIKELY(!*id)) {
            return unexpected{ std::make_error_code(std::errc::operation_not_supported) };
        }

        return **id;
    }

    [[nodiscard]] auto check_mount(file_descriptor_ref fd) const -> os::Result<void>
    {
        const auto actual = read_mount_id(fd);
        if (UNLIKELY(!actual)) {
            return unexpected{ actual.error() };
        }

        if (UNLIKELY(*actual != mount_id)) {
            return unexpected{ std::make_error_code(std::errc::cross_device_link) };
        }

        return { };
    }

    [[nodiscard]] auto pin(file_descriptor_ref parent,
                           const path &name,
                           bool require_directory) const -> os::Result<file_descriptor>
    {
        auto entry = pin_component(parent, name, require_directory);
        if (UNLIKELY(!entry)) {
            return unexpected{ entry.error() };
        }

        if (auto check = check_mount(*entry); UNLIKELY(!check)) {
            return unexpected{ check.error() };
        }

        return entry;
    }

    [[nodiscard]] auto self_fd_directory() const -> os::Result<dir_fd>
    {
        const auto process = pin(root, fmt::format("{}", self), true);
        if (UNLIKELY(!process)) {
            return unexpected{ process.error() };
        }

        return pin(*process, "fd", true).transform([](file_descriptor fd) {
            return dir_fd{ std::move(fd) };
        });
    }
};

} // namespace

auto procfs_mount::open() -> os::Result<procfs_mount>
{
    return os::open("/proc", directory).and_then(capture);
}

auto procfs_mount::capture(file_descriptor fd) -> os::Result<procfs_mount>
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

    if (auto pid = read_self_pid(fd); UNLIKELY(!pid)) {
        return unexpected{ pid.error() };
    }

    return procfs_mount{ dir_fd{ std::move(fd) } };
}

auto procfs_mount::duplicate() const -> os::Result<procfs_mount>
{
    return os::fcntl_dupfd_cloexec(root_.ref(), 0).transform([](file_descriptor fd) {
        return procfs_mount{ dir_fd{ std::move(fd) } };
    });
}

auto procfs_mount::self_pid() const -> os::Result<pid_t>
{
    return read_self_pid(root_.ref());
}

auto procfs_mount::open_self_fd_directory() const -> os::Result<dir_fd>
{
    // The mounted PID view can differ from getpid() after CLONE_NEWPID.
    constexpr auto self_resolve =
      openat2_resolve::beneath | openat2_resolve::no_magic_links | openat2_resolve::no_xdev;
    auto attempt = try_kernel(root_,
                              "self/fd",
                              { directory, std::filesystem::perms::none, self_resolve },
                              descriptor_fallback);
    if (!attempt.fallback) {
        return std::move(attempt.entry).transform([](file_descriptor fd) {
            return dir_fd{ std::move(fd) };
        });
    }

    return legacy_lookup::start(root_.ref()).and_then([](const legacy_lookup &legacy) {
        return legacy.self_fd_directory();
    });
}

} // namespace linyaps_box::infra
