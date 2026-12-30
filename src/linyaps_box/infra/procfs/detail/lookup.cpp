// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/procfs/detail/lookup.h"

#include "linyaps_box/io/stream.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/utils/integral.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/format.h>
#include <linux/magic.h>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace linyaps_box::infra::detail {

namespace {

using os::dir_fd;
using os::file_descriptor;
using os::file_descriptor_ref;
using os::unexpected;
using os::sys::access_mode;
using os::sys::open_flag;
using os::sys::open_option;
using os::sys::openat2_resolve;
using std::filesystem::path;
using optional_fd = std::optional<file_descriptor>;

constexpr auto descriptor_fallback = fallback_policy::probe_eperm;

constexpr auto resolve =
  openat2_resolve::beneath | openat2_resolve::no_symlinks | openat2_resolve::no_xdev;
constexpr auto safe_flags = open_flag::cloexec | open_flag::no_follow;
constexpr open_option directory{ safe_flags | open_flag::directory, access_mode::path };

constexpr auto same_inode(const struct stat &a, const struct stat &b) noexcept -> bool
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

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

auto optional_entry(os::Result<file_descriptor> entry) -> os::Result<optional_fd>
{
    if (UNLIKELY(!entry)) {
        if (entry.error() == std::errc::no_such_file_or_directory) {
            return std::nullopt;
        }

        return unexpected{ entry.error() };
    }

    return optional_fd{ std::move(*entry) };
}

auto required(os::Result<optional_fd> entry) -> os::Result<file_descriptor>
{
    if (UNLIKELY(!entry)) {
        return unexpected{ entry.error() };
    }

    if (UNLIKELY(!*entry)) {
        return unexpected{ std::make_error_code(std::errc::no_such_file_or_directory) };
    }

    return std::move(**entry);
}

} // namespace

auto proc_lookup::legacy_lookup::start(file_descriptor_ref root) -> os::Result<legacy_lookup>
{
    return read_self_pid(root).and_then([root](pid_t pid) {
        return start(root, pid);
    });
}

auto proc_lookup::legacy_lookup::start(file_descriptor_ref root, pid_t pid)
  -> os::Result<legacy_lookup>
{
    const auto id = mount_id_from_statx(root);
    if (id && *id) {
        return legacy_lookup{ root, pid, source::statx, **id };
    }

    if (!id && id.error() != std::errc::function_not_supported) {
        return unexpected{ id.error() };
    }

    return mount_id_from_fdinfo(root, root, pid)
      .transform([root, pid](std::uint64_t value) noexcept {
          return legacy_lookup{ root, pid, source::fdinfo, value };
      });
}

auto proc_lookup::legacy_lookup::read_mount_id(file_descriptor_ref fd) const
  -> os::Result<std::uint64_t>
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

auto proc_lookup::legacy_lookup::check_mount(file_descriptor_ref fd) const -> os::Result<void>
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

auto proc_lookup::legacy_lookup::pin(file_descriptor_ref parent,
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

auto proc_lookup::legacy_lookup::open_self_fd_directory() const -> os::Result<dir_fd>
{
    const auto process = pin(root, fmt::format("{}", self), true);
    if (UNLIKELY(!process)) {
        return unexpected{ process.error() };
    }

    return pin(*process, "fd", true).transform([](file_descriptor fd) {
        return dir_fd{ std::move(fd) };
    });
}

auto proc_lookup::legacy_lookup::reopen_regular(file_descriptor_ref located, access_mode mode) const
  -> os::Result<file_descriptor>
{
    const auto st = regular_stat(located);
    if (UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    // Reopen the pinned object through its own magic link, never the original name.
    const auto dir = open_self_fd_directory();
    if (UNLIKELY(!dir)) {
        return unexpected{ dir.error() };
    }

    const auto number = fmt::format("{}", located);
    const auto link = pin(dir->ref(), number, false);
    if (UNLIKELY(!link)) {
        return unexpected{ link.error() };
    }

    auto file = os::openat(*dir, number, { open_flag::cloexec | open_flag::no_ctty, mode });
    if (UNLIKELY(!file)) {
        return unexpected{ file.error() };
    }

    if (auto check = check_mount(*file); UNLIKELY(!check)) {
        return unexpected{ check.error() };
    }

    const auto reopened = os::fstat(*file);
    if (UNLIKELY(!reopened)) {
        return unexpected{ reopened.error() };
    }

    if (UNLIKELY(!same_inode(*st, *reopened))) {
        return unexpected{ std::make_error_code(std::errc::state_not_recoverable) };
    }

    return file;
}

auto proc_lookup::legacy_lookup::locate(file_descriptor_ref parent,
                                        const path &relative,
                                        open_option option) const -> os::Result<optional_fd>
{
    optional_fd current;
    const auto leaf_name = std::prev(relative.end());
    for (auto part = relative.begin(); part != leaf_name; ++part) {
        auto next = pin(parent, *part, true);
        if (UNLIKELY(!next)) {
            return unexpected{ next.error() };
        }

        current.emplace(std::move(*next));
        parent = current->ref();
    }

    const bool require_directory = option.flags().contains(open_flag::directory);
    auto leaf = optional_entry(pin_component(parent, *leaf_name, require_directory));
    if (!leaf || !*leaf) {
        return leaf;
    }

    if (auto check = check_mount(**leaf); UNLIKELY(!check)) {
        return unexpected{ check.error() };
    }

    const auto mode = option.acc_mode();
    if (mode == access_mode::path) {
        return leaf;
    }

    return reopen_regular(**leaf, mode).transform([](file_descriptor fd) {
        return optional_fd{ std::move(fd) };
    });
}

auto proc_lookup::self_pid(const procfs &proc) -> os::Result<pid_t>
{
    return read_self_pid(proc.root_.ref());
}

auto proc_lookup::open_self_fd_directory(const procfs &proc) -> os::Result<self_fd_directory>
{
    // The mounted PID view can differ from getpid() after CLONE_NEWPID.
    const auto owner = self_pid(proc);
    if (UNLIKELY(!owner)) {
        return unexpected{ owner.error() };
    }

    constexpr auto self_resolve =
      openat2_resolve::beneath | openat2_resolve::no_magic_links | openat2_resolve::no_xdev;
    auto attempt = try_kernel(proc.root_,
                              "self/fd",
                              { directory, std::filesystem::perms::none, self_resolve },
                              descriptor_fallback);
    if (!attempt.fallback) {
        return std::move(attempt.entry).transform([pid = *owner](file_descriptor fd) noexcept {
            return self_fd_directory{ dir_fd{ std::move(fd) }, pid };
        });
    }

    return legacy_lookup::start(proc.root_.ref(), *owner)
      .and_then(&legacy_lookup::open_self_fd_directory)
      .transform([pid = *owner](dir_fd dir) noexcept {
          return self_fd_directory{ std::move(dir), pid };
      });
}

auto proc_lookup::open(const path &relative, open_option option) -> os::Result<file_descriptor>
{
    return required(locate(root_, relative, option));
}

auto proc_lookup::try_open(const path &relative, open_option option) -> os::Result<optional_fd>
{
    if (!relative.has_parent_path()) {
        return locate(root_, relative, option);
    }

    return open(relative.parent_path(), directory)
      .and_then([this, &relative, option](file_descriptor fd) {
          return locate(dir_fd{ std::move(fd) }, relative.filename(), option);
      });
}

auto proc_lookup::locate(const dir_fd &parent, const path &relative, open_option option)
  -> os::Result<optional_fd>
{
    const auto mode = option.acc_mode();
    if (legacy_) {
        return legacy_->locate(parent.ref(), relative, option);
    }

    auto attempt = try_kernel(parent,
                              root_,
                              relative,
                              { option, std::filesystem::perms::none, resolve },
                              policy_);
    if (attempt.fallback) {
        auto legacy = legacy_lookup::start(root_.get().ref());
        if (UNLIKELY(!legacy)) {
            return unexpected{ legacy.error() };
        }

        legacy_.emplace(*legacy);
        return legacy_->locate(parent.ref(), relative, option);
    }

    auto entry = optional_entry(std::move(attempt.entry));
    if (!entry || !*entry || mode == access_mode::path) {
        return entry;
    }

    if (auto st = regular_stat(**entry); UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    return entry;
}

} // namespace linyaps_box::infra::detail
