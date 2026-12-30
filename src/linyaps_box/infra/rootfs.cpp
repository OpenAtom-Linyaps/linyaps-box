// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/rootfs.h"

#include "linyaps_box/infra/detail/path_lookup.h"
#include "linyaps_box/infra/procfs/detail/descriptor_access.h"
#include "linyaps_box/infra/procfs/procfs.h"
#include "linyaps_box/infra/procfs/sysctl.h"
#include "linyaps_box/log/macro.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/os/mount.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/std.h>
#include <linux/magic.h>
#include <sys/fsuid.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace linyaps_box::infra {
namespace {

using os::Result;
using os::unexpected;
using os::sys::access_mode;
using os::sys::at_flag;
using os::sys::open_flag;
using os::sys::open_option;
using os::sys::openat2_resolve;

[[nodiscard]] auto reject_embedded_nul(const std::filesystem::path &path) noexcept -> Result<void>
{
    if (UNLIKELY(path.native().find('\0') != std::string::npos)) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }
    return { };
}

[[nodiscard]] auto has_trailing_slash(const std::filesystem::path &p) noexcept -> bool
{
    return !p.native().empty() && p.native().back() == std::filesystem::path::preferred_separator;
}

[[nodiscard]] auto strip_trailing_slashes(const std::filesystem::path &p) noexcept
  -> std::filesystem::path
{
    if (!has_trailing_slash(p)) {
        return p;
    }

    const std::string_view text = p.native();
    const auto last = text.find_last_not_of(std::filesystem::path::preferred_separator);
    if (last == std::string_view::npos) {
        return { };
    }

    return std::filesystem::path{ text.substr(0, last + 1) };
}

[[nodiscard]] auto has_trailing_dot_or_dotdot(const std::filesystem::path &p) noexcept -> bool
{
    if (p.empty()) {
        return false;
    }

    const auto last = std::prev(p.end());
    return last->native() == "." || last->native() == "..";
}

[[nodiscard]] auto is_valid_leaf_name(std::string_view name) noexcept -> bool
{
    return !name.empty() && name != "." && name != ".."
      && std::none_of(name.begin(), name.end(), [](char c) noexcept {
             return c == '/' || c == '\0';
         });
}

[[nodiscard]] auto as_directory_fd(os::file_descriptor fd) noexcept -> os::dir_fd
{
    return os::dir_fd{ std::move(fd) };
}

[[nodiscard]] auto pin_directory_at(os::at_base base,
                                    const std::filesystem::path &path,
                                    utils::bitflags<open_flag> flag = open_flag::none) noexcept
  -> Result<os::dir_fd>
{
    auto flags = open_flag::directory | open_flag::cloexec;
    flags |= flag;

    return os::openat(base, path, { flags, access_mode::path }).transform(as_directory_fd);
}

} // namespace

rootfs::rootfs(os::dir_fd fd, procfs proc) noexcept
    : fd_{ std::move(fd) }
    , proc_{ std::move(proc) }
{
}

auto rootfs::valid() const noexcept -> bool
{
    return fd_.valid();
}

auto rootfs::fd() const & noexcept -> int
{
    return fd_.get();
}

auto rootfs::ref() const & noexcept -> os::file_descriptor_ref
{
    return fd_.ref();
}

auto rootfs::open(std::filesystem::path root, procfs proc) noexcept -> os::Result<rootfs>
{
    if (auto valid = reject_embedded_nul(root); UNLIKELY(!valid)) {
        return unexpected{ valid.error() };
    }

    // A trailing slash would make openat follow a final symlink despite O_NOFOLLOW.
    if (has_trailing_slash(root)) {
        const auto stripped = strip_trailing_slashes(root);
        root = stripped.empty() ? std::filesystem::path{ "/" } : stripped;
    }

    return pin_directory_at(os::at_base::cwd(), root, open_flag::no_follow)
      .transform([&proc](os::dir_fd fd) noexcept {
          return rootfs{ std::move(fd), std::move(proc) };
      });
}

auto rootfs::reopen_after_mount() noexcept -> os::Result<void>
{
    assert(valid());

    const auto fds = detail::descriptor_access::open(proc_);
    if (UNLIKELY(!fds)) {
        return unexpected{ fds.error() };
    }

    const auto old_path = fds->fd_path(fd_.ref()).transform([](std::string text) {
        return std::filesystem::path{ std::move(text) };
    });

    if (UNLIKELY(!old_path)) {
        return unexpected{ old_path.error() };
    }

    auto fd_res = pin_directory_at(os::at_base::cwd(), *old_path, open_flag::no_follow);
    if (UNLIKELY(!fd_res)) {
        return unexpected{ std::move(fd_res).error() };
    }
    auto new_root = std::move(*fd_res);

    auto new_path = fds->fd_path(new_root.ref());
    if (UNLIKELY(!new_path)) {
        return unexpected{ new_path.error() };
    }

    if (UNLIKELY(*new_path != old_path->native()
                 && std::filesystem::path{ std::move(*new_path) } != *old_path)) {
        return unexpected{ std::make_error_code(std::errc::permission_denied) };
    }

    fd_ = std::move(new_root);
    return { };
}

namespace {

struct lookup_scope
{
    std::reference_wrapper<const os::dir_fd> root;
    std::reference_wrapper<const procfs> proc;
};

[[nodiscard]] auto try_openat2_in_root(const os::dir_fd &root_fd,
                                       const std::filesystem::path &path,
                                       open_option option) noexcept -> detail::lookup_attempt
{
    constexpr auto scoped_resolve = openat2_resolve::in_root | openat2_resolve::no_magic_links;
    constexpr auto kernel_fallback = detail::fallback_policy::probe_eperm;

    // Concurrent renames can cause transient EAGAIN under RESOLVE_IN_ROOT.
    // With O_NONBLOCK, EAGAIN may instead signal a conflicting file lease.
    constexpr unsigned max_eagain_retries = 128;
    auto retries_left = option.flags().contains(open_flag::non_block) ? 0U : max_eagain_retries;
    const os::sys::open_how how{ option, std::filesystem::perms::none, scoped_resolve };
    while (true) {
        auto attempt = detail::try_kernel(root_fd, path, how, kernel_fallback);
        if (LIKELY(attempt.entry || attempt.fallback || retries_left == 0
                   || attempt.entry.error() != std::errc::resource_unavailable_try_again)) {
            return attempt;
        }
        --retries_left;
    }
}

// Linux checks symlink ownership against the fsuid, which can differ from the euid.
// An invalid uid queries the fsuid without changing it.
[[nodiscard]] auto current_fsuid() noexcept -> uid_t
{
    return static_cast<uid_t>(::setfsuid(static_cast<uid_t>(-1)));
}

[[nodiscard]] auto check_trailing_symlink_access(const procfs &proc,
                                                 os::file_descriptor_ref dir_fd,
                                                 const struct stat &link_st) -> Result<void>
{
    const auto fsuid = current_fsuid();

    if (link_st.st_uid == fsuid) {
        return { };
    }

    auto dir_st = os::fstat(dir_fd);
    if (UNLIKELY(!dir_st)) {
        return unexpected{ std::move(dir_st).error() };
    }

    constexpr auto sticky_writable =
      std::filesystem::perms::sticky_bit | std::filesystem::perms::others_write;

    const auto fs_perm = std::filesystem::perms::mask & std::filesystem::perms{ dir_st->st_mode };

    if ((fs_perm & sticky_writable) != sticky_writable) {
        return { };
    }

    if (link_st.st_uid == dir_st->st_uid) {
        return { };
    }

    if (!sysctl{ proc }.protected_symlinks()) {
        return { };
    }

    return unexpected{ std::make_error_code(std::errc::permission_denied) };
}

[[nodiscard]] auto read_symlink_for_traversal(const procfs &proc,
                                              os::file_descriptor_ref parent,
                                              os::file_descriptor_ref link,
                                              const struct stat &st,
                                              bool trailing) -> Result<std::filesystem::path>
{
    const auto fs = os::fstatfs(link);
    if (UNLIKELY(!fs)) {
        return unexpected{ fs.error() };
    }

    if (UNLIKELY(os::sys::decode_f_flags(static_cast<unsigned long>(fs->f_flags))
                   .contains(os::sys::statfs_flag::nosymfollow))) {
        return unexpected{ std::make_error_code(std::errc::too_many_symbolic_link_levels) };
    }

    if (trailing) {
        if (auto allowed = check_trailing_symlink_access(proc, parent, st); UNLIKELY(!allowed)) {
            return unexpected{ allowed.error() };
        }
    }

    auto text = os::readlinkat(link, "");
    if (UNLIKELY(!text)) {
        return unexpected{ text.error() };
    }

    if (UNLIKELY(text->empty())) {
        return unexpected{ std::make_error_code(std::errc::no_such_file_or_directory) };
    }

    std::filesystem::path target{ std::move(*text) };
    if (UNLIKELY(target.is_absolute()
                 && (fs->f_type == PROC_SUPER_MAGIC || fs->f_type == AAFS_MAGIC))) {
        return unexpected{ std::make_error_code(std::errc::too_many_symbolic_link_levels) };
    }

    return target;
}

class expected_path
{
public:
    explicit expected_path(std::string root) noexcept
        : root_{ std::move(root) }
    {
        assert(!root_.empty());
    }

    [[nodiscard]] auto at_root() const noexcept -> bool { return relative_.empty(); }

    void descend(std::string_view name)
    {
        assert(is_valid_leaf_name(name));
        if (!at_root()) {
            relative_.push_back('/');
        }

        relative_.append(name);
    }

    void ascend() noexcept
    {
        assert(!at_root());
        const auto slash = relative_.rfind('/');
        relative_.resize(slash == std::string::npos ? 0 : slash);
    }

    void reset_to_root() noexcept { relative_.clear(); }

    [[nodiscard]] auto matches(std::string_view current) const -> bool
    {
        if (at_root()) {
            return matches_root(current);
        }

        return matches_spelling(current)
          || std::filesystem::path{ current } == std::filesystem::path{ root_ } / relative_;
    }

    [[nodiscard]] auto matches_root(std::string_view current) const -> bool
    {
        return current == root_
          || std::filesystem::path{ current } == std::filesystem::path{ root_ };
    }

private:
    [[nodiscard]] auto matches_spelling(std::string_view current) const noexcept -> bool
    {
        if (current.substr(0, root_.size()) != root_) {
            return false;
        }

        current.remove_prefix(root_.size());
        if (root_.back() != '/') {
            if (current.empty() || current.front() != '/') {
                return false;
            }

            current.remove_prefix(1);
        }

        return current == relative_;
    }

    std::string root_;
    std::string relative_;
};

// A concurrent rename can move the pinned directory or its root during the walk.
[[nodiscard]] auto verify_walk_paths(const detail::descriptor_access &fds,
                                     os::file_descriptor_ref root_fd,
                                     os::file_descriptor_ref current_fd,
                                     const expected_path &expected) noexcept -> Result<void>
{
    const auto current_path = fds.fd_path(current_fd);
    if (UNLIKELY(!current_path)) {
        return unexpected{ current_path.error() };
    }

    if (UNLIKELY(!expected.matches(*current_path))) {
        return unexpected{ std::make_error_code(std::errc::permission_denied) };
    }

    const auto now = fds.fd_path(root_fd);
    if (UNLIKELY(!now)) {
        return unexpected{ now.error() };
    }

    if (UNLIKELY(!expected.matches_root(*now))) {
        return unexpected{ std::make_error_code(std::errc::state_not_recoverable) };
    }

    return { };
}

enum class lookup_mode : std::uint8_t {
    follow_final_symlink,
    no_follow_final_symlink,
    directory_prefix,
};

struct resolved_prefix
{
    os::file_descriptor fd;
    // Resume in the original path so mkdir cannot create a dangling symlink's target.
    std::filesystem::path::iterator first_unresolved;
};

auto root_as_prefix(const os::dir_fd &root,
                    std::filesystem::path::iterator first_unresolved) noexcept
  -> Result<resolved_prefix>
{
    return os::fcntl_dupfd_cloexec(root.ref(), 0)
      .transform([first_unresolved](os::file_descriptor fd) noexcept {
          return resolved_prefix{ std::move(fd), first_unresolved };
      });
}

// Keep the last fully resolved input component pinned while expanding a symlink.
// A missing target must resume mkdir at the original link, never inside its target.
class path_walk
{
    using component = std::filesystem::path;
    using iterator = component::iterator;

public:
    path_walk(const detail::descriptor_access &fds,
              lookup_scope scope,
              lookup_mode mode,
              os::file_descriptor initial,
              std::string root_path) noexcept
        : fds_{ fds }
        , scope_{ scope }
        , mode_{ mode }
        , prefix_fd_{ std::move(initial) }
        , expected_{ std::move(root_path) }
    {
    }

    auto resolve(iterator input, iterator end) && -> Result<resolved_prefix>
    {
        // A trailing slash requires a directory even though its component is empty.
        const component dot{ "." };
        while (input != end) {
            const auto next = std::next(input);
            const auto expanded = pop_link_component();
            const auto &part = expanded ? *expanded : *input;
            const auto result = resolve_component(part.empty() ? dot : part, next, end);
            if (UNLIKELY(!result)) {
                return unexpected{ result.error() };
            }

            if (*result == step_result::missing_component) {
                return resolved_prefix{ std::move(prefix_fd_), input };
            }

            if (*result == step_result::pinned_final_symlink) {
                return resolved_prefix{ std::move(*candidate_fd_), end };
            }

            if (!link_components_.empty()) {
                continue;
            }

            if (candidate_fd_) {
                prefix_fd_ = std::move(*candidate_fd_);
                candidate_fd_.reset();
            }

            input = next;
        }

        return verify_position().transform([this, end]() noexcept {
            return resolved_prefix{ std::move(prefix_fd_), end };
        });
    }

private:
    enum class step_result : std::uint8_t {
        continue_walk,
        missing_component,
        pinned_final_symlink,
    };

    [[nodiscard]] auto current_fd() const noexcept -> os::file_descriptor_ref
    {
        return candidate_fd_ ? candidate_fd_->ref() : prefix_fd_.ref();
    }

    [[nodiscard]] auto verify_position() const noexcept -> Result<void>
    {
        return verify_walk_paths(fds_, scope_.root.get().ref(), current_fd(), expected_);
    }

    auto pop_link_component() noexcept -> std::optional<component>
    {
        if (link_components_.empty()) {
            return std::nullopt;
        }

        auto part = std::move(link_components_.back());
        link_components_.pop_back();
        return part;
    }

    auto ascend() noexcept -> Result<void>
    {
        // A bind mount can share the root inode without being the root of this walk.
        if (!expected_.at_root()) {
            auto up = os::openat(current_fd(),
                                 "..",
                                 { open_flag::cloexec | open_flag::no_follow, access_mode::path });
            if (UNLIKELY(!up)) {
                return unexpected{ up.error() };
            }

            candidate_fd_.emplace(std::move(*up));
            expected_.ascend();
        }

        return verify_position();
    }

    [[nodiscard]] auto is_trailing_symlink(iterator next, iterator end) const noexcept -> bool
    {
        // For fs.protected_symlinks, "link/" is trailing but "link/." is intermediate.
        return mode_ != lookup_mode::directory_prefix && (next == end || next->empty())
          && std::all_of(link_components_.begin(),
                         link_components_.end(),
                         [](const component &suffix) noexcept {
                             return suffix.empty();
                         });
    }

    auto expand_symlink(os::file_descriptor_ref link, const struct stat &st, bool trailing)
      -> Result<void>
    {
        if (UNLIKELY(--symlinks_left_ < 0)) {
            return unexpected{ std::make_error_code(std::errc::too_many_symbolic_link_levels) };
        }

        const auto target =
          read_symlink_for_traversal(scope_.proc, current_fd(), link, st, trailing);
        if (UNLIKELY(!target)) {
            return unexpected{ target.error() };
        }

        LINYAPS_BOX_LOG_DEBUG("symlink -> {}", *target);

        auto first = target->begin();
        if (target->is_absolute()) {
            auto root = os::fcntl_dupfd_cloexec(scope_.root.get().ref(), 0);
            if (UNLIKELY(!root)) {
                return unexpected{ root.error() };
            }
            candidate_fd_.emplace(std::move(*root));
            expected_.reset_to_root();
            ++first;
        }

        std::reverse_copy(first, target->end(), std::back_inserter(link_components_));

        return { };
    }

    auto resolve_component(const component &name, iterator next, iterator end)
      -> Result<step_result>
    {
        if (name.native() == "..") {
            return ascend().transform([]() noexcept {
                return step_result::continue_walk;
            });
        }

        auto entry = detail::pin_component(current_fd(), name);
        if (UNLIKELY(!entry)) {
            if (entry.error() == std::errc::no_such_file_or_directory) {
                return step_result::missing_component;
            }
            return unexpected{ entry.error() };
        }

        const auto st = os::fstatat(*entry, "", at_flag::empty_path | at_flag::symlink_nofollow);
        if (UNLIKELY(!st)) {
            return unexpected{ st.error() };
        }

        const auto type = os::to_fs_file_type(st->st_mode);
        const bool is_final = link_components_.empty() && next == end;
        if (type == std::filesystem::file_type::symlink) {
            if (mode_ == lookup_mode::no_follow_final_symlink && is_final) {
                candidate_fd_.emplace(std::move(*entry));
                return step_result::pinned_final_symlink;
            }

            return expand_symlink(entry->ref(), *st, is_trailing_symlink(next, end))
              .transform([]() noexcept {
                  return step_result::continue_walk;
              });
        }

        if (UNLIKELY(type != std::filesystem::file_type::directory && !is_final)) {
            return unexpected{ std::make_error_code(std::errc::not_a_directory) };
        }

        if (name.native() != ".") {
            expected_.descend(name.native());
        }

        candidate_fd_.emplace(std::move(*entry));
        return step_result::continue_walk;
    }

    std::reference_wrapper<const detail::descriptor_access> fds_;
    lookup_scope scope_;
    lookup_mode mode_;
    os::file_descriptor prefix_fd_;
    std::optional<os::file_descriptor> candidate_fd_;
    expected_path expected_;
    std::vector<component> link_components_;
    // Separate openat calls do not share a symlink traversal limit.
    int symlinks_left_{ 128 };
};

auto walk_existing_prefix(const detail::descriptor_access &fds,
                          lookup_scope scope,
                          const std::filesystem::path &path,
                          lookup_mode mode) -> Result<resolved_prefix>
{
    auto input = path.begin();
    const auto end = path.end();
    if (input != end && path.has_root_directory()) {
        ++input;
    }

    if (input == end) {
        return root_as_prefix(scope.root, end);
    }

    const auto root_fd = scope.root.get().ref();
    auto root_proc_path = fds.fd_path(root_fd);
    if (UNLIKELY(!root_proc_path)) {
        return unexpected{ root_proc_path.error() };
    }

    return os::fcntl_dupfd_cloexec(root_fd, 0).and_then([&](os::file_descriptor initial) {
        return path_walk{ fds, scope, mode, std::move(initial), std::move(*root_proc_path) }
          .resolve(input, end);
    });
}

auto walk_full_path(const detail::descriptor_access &fds,
                    lookup_scope scope,
                    const std::filesystem::path &path,
                    lookup_mode mode) -> Result<os::file_descriptor>
{
    auto prefix = walk_existing_prefix(fds, scope, path, mode);
    if (UNLIKELY(!prefix)) {
        return unexpected{ std::move(prefix).error() };
    }

    if (UNLIKELY(prefix->first_unresolved != path.end())) {
        return unexpected{ std::make_error_code(std::errc::no_such_file_or_directory) };
    }

    return std::move(prefix->fd);
}

auto pin_path(lookup_scope scope, const std::filesystem::path &path, lookup_mode mode)
  -> Result<os::file_descriptor>
{
    auto flags = open_flag::cloexec;
    if (mode == lookup_mode::no_follow_final_symlink) {
        flags |= open_flag::no_follow;
    }

    auto attempt = try_openat2_in_root(scope.root, path, { flags, access_mode::path });
    if (LIKELY(!attempt.fallback)) {
        return std::move(attempt.entry);
    }

    return detail::descriptor_access::open(scope.proc)
      .and_then([&](const detail::descriptor_access &fds) {
          return walk_full_path(fds, scope, path, mode);
      });
}

auto require_directory(os::file_descriptor fd) noexcept -> Result<os::file_descriptor>
{
    const auto st = os::fstat(fd.ref());
    if (UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    if (const auto type = os::to_fs_file_type(st->st_mode);
        UNLIKELY(type != std::filesystem::file_type::directory)) {
        return unexpected{ std::make_error_code(std::errc::not_a_directory) };
    }

    return fd;
}

// openat(2) can silently ignore O_PATH flags that openat2(2) rejects.
constexpr auto valid_fallback_open_options(open_option opt) noexcept -> bool
{
    constexpr auto path_flags = open_flag::directory | open_flag::no_follow | open_flag::cloexec;
    return opt.acc_mode() != access_mode::path || path_flags.contains(opt.flags());
}

auto open_via_walk(lookup_scope scope, const std::filesystem::path &path, const open_option &opt)
  -> Result<os::file_descriptor>
{
    if (UNLIKELY(!valid_fallback_open_options(opt))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const auto mode = opt.flags().contains(open_flag::no_follow)
      ? lookup_mode::no_follow_final_symlink
      : lookup_mode::follow_final_symlink;
    const auto fds = detail::descriptor_access::open(scope.proc);
    if (UNLIKELY(!fds)) {
        return unexpected{ fds.error() };
    }

    auto pinned = walk_full_path(*fds, scope, path, mode);
    if (UNLIKELY(!pinned)) {
        return unexpected{ pinned.error() };
    }

    if (opt.acc_mode() != access_mode::path) {
        return fds->reopen_fd(*pinned, opt);
    }

    if (opt.flags().contains(open_flag::directory)) {
        return require_directory(std::move(*pinned));
    }

    return pinned;
}

} // namespace

auto rootfs::open(const std::filesystem::path &path, open_option opt) const
  -> os::Result<os::file_descriptor>
{
    assert(valid());

    if (UNLIKELY(opt.flags().intersects(open_flag::create | open_flag::exclusive)
                 || opt.flags().contains(open_flag::tmpfile))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    if (auto valid = reject_embedded_nul(path); UNLIKELY(!valid)) {
        return unexpected{ valid.error() };
    }

    if (UNLIKELY(path.empty())) {
        return unexpected{ std::make_error_code(std::errc::no_such_file_or_directory) };
    }

    auto effective_flags = opt.flags() | open_flag::cloexec;
    if (opt.acc_mode() != access_mode::path) {
        effective_flags |= open_flag::no_ctty;
    }

    opt = { effective_flags, opt.acc_mode() };

    auto attempt = try_openat2_in_root(fd_, path, opt);
    if (LIKELY(!attempt.fallback)) {
        return std::move(attempt.entry);
    }

    return open_via_walk({ fd_, proc_ }, path, opt);
}

auto rootfs::open_directory(const std::filesystem::path &path, os::directory_mode mode) const
  -> os::Result<os::dir_fd>
{
    if (UNLIKELY(mode != os::directory_mode::lookup && mode != os::directory_mode::read_only)) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const auto access =
      mode == os::directory_mode::lookup ? access_mode::path : access_mode::read_only;
    return open(path, { open_flag::directory | open_flag::cloexec, access })
      .transform(as_directory_fd);
}

auto rootfs::readlink(const std::filesystem::path &path) const -> os::Result<std::filesystem::path>
{
    assert(valid());

    if (auto valid = reject_embedded_nul(path); UNLIKELY(!valid)) {
        return unexpected{ valid.error() };
    }

    const auto read_target = [](const os::file_descriptor &pinned) {
        // Only readlinkat(fd, "") uses ENOENT for a non-symlink. Lookup can fail with ENOENT too.
        return os::readlinkat(pinned.ref(), "").transform_error([](std::error_code error) noexcept {
            return error == std::errc::no_such_file_or_directory
              ? std::make_error_code(std::errc::invalid_argument)
              : error;
        });
    };

    return pin_path({ fd_, proc_ }, path, lookup_mode::no_follow_final_symlink)
      .and_then(read_target)
      .transform([](std::string target) {
          return std::filesystem::path{ std::move(target) };
      });
}

namespace {

[[nodiscard]] auto try_openat2_directory_prefix(const os::dir_fd &root,
                                                const std::filesystem::path &prefix)
  -> detail::lookup_attempt
{
    // The prefix must stay intermediate for fs.protected_symlinks.
    return try_openat2_in_root(root,
                               prefix / ".",
                               { open_flag::cloexec | open_flag::directory, access_mode::path });
}

auto pin_directory_prefix(lookup_scope scope, const std::filesystem::path &parent)
  -> Result<os::file_descriptor>
{
    if (parent.empty() || parent.native() == "/") {
        return os::fcntl_dupfd_cloexec(scope.root.get().ref(), 0);
    }

    auto attempt = try_openat2_directory_prefix(scope.root, parent);
    if (LIKELY(!attempt.fallback)) {
        return std::move(attempt.entry);
    }

    return detail::descriptor_access::open(scope.proc)
      .and_then([&](const detail::descriptor_access &fds) {
          return walk_full_path(fds, scope, parent, lookup_mode::directory_prefix);
      })
      .and_then(require_directory);
}

struct resolved_parent
{
    os::file_descriptor dir;
    std::string name;
};

auto resolve_parent(lookup_scope scope, const std::filesystem::path &path)
  -> Result<resolved_parent>
{
    if (auto valid = reject_embedded_nul(path); UNLIKELY(!valid)) {
        return unexpected{ valid.error() };
    }

    auto name = path.filename().string();
    if (UNLIKELY(!is_valid_leaf_name(name))) {
        return unexpected{ std::make_error_code(name.empty() ? std::errc::no_such_file_or_directory
                                                             : std::errc::invalid_argument) };
    }

    return pin_directory_prefix(scope, path.parent_path())
      .transform([&name](os::file_descriptor dir) {
          return resolved_parent{ std::move(dir), std::move(name) };
      });
}

auto resolve_existing_prefix(lookup_scope scope, const std::filesystem::path &path)
  -> Result<resolved_prefix>
{
    auto first_unresolved = path.end();
    if (path.empty()) {
        return root_as_prefix(scope.root, first_unresolved);
    }

    auto attempt = try_openat2_in_root(scope.root, path, { open_flag::cloexec, access_mode::path });
    std::filesystem::path prefix;
    while (!attempt.fallback) {
        if (attempt.entry) {
            return resolved_prefix{ std::move(*attempt.entry), first_unresolved };
        }

        const auto error = attempt.entry.error();
        if (UNLIKELY(first_unresolved == path.begin()
                     || (error != std::errc::no_such_file_or_directory
                         && error != std::errc::not_a_directory))) {
            return unexpected{ error };
        }

        prefix = (first_unresolved == path.end() ? path : prefix).parent_path();
        --first_unresolved;
        if (prefix.empty() || prefix == prefix.root_path()) {
            return root_as_prefix(scope.root, first_unresolved);
        }

        attempt = try_openat2_directory_prefix(scope.root, prefix);
    }

    return detail::descriptor_access::open(scope.proc)
      .and_then([&](const detail::descriptor_access &fds) {
          return walk_existing_prefix(fds, scope, path, lookup_mode::follow_final_symlink);
      });
}

[[nodiscard]] constexpr auto valid_mkdir_perm(std::filesystem::perms perm) noexcept -> bool
{
    // mkdirat silently ignores unsupported mode bits.
    constexpr auto allowed = std::filesystem::perms::all | std::filesystem::perms::sticky_bit;
    return (perm & allowed) == perm;
}

} // namespace

auto rootfs::create_directory(const std::filesystem::path &path,
                              std::filesystem::perms perm) const noexcept -> os::Result<os::dir_fd>
{
    assert(valid());

    if (UNLIKELY(!valid_mkdir_perm(perm))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const auto clean = strip_trailing_slashes(path);
    if (UNLIKELY(clean.empty())) {
        return unexpected{ std::make_error_code(path.empty() ? std::errc::no_such_file_or_directory
                                                             : std::errc::file_exists) };
    }

    auto parent_res = resolve_parent({ fd_, proc_ }, clean);
    if (UNLIKELY(!parent_res)) {
        return unexpected{ std::move(parent_res).error() };
    }

    const auto parent = parent_res->dir.ref();
    const auto &name = parent_res->name;
    return os::mkdirat(parent, name, perm).and_then([parent, &name]() noexcept {
        return pin_directory_at(parent, name, open_flag::no_follow);
    });
}

auto rootfs::create_directories(const std::filesystem::path &path,
                                std::filesystem::perms perms) const -> os::Result<os::dir_fd>
{
    assert(valid());

    if (auto valid = reject_embedded_nul(path); UNLIKELY(!valid)) {
        return unexpected{ valid.error() };
    }

    if (UNLIKELY(!valid_mkdir_perm(perms))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    auto prefix = resolve_existing_prefix({ fd_, proc_ }, path);
    if (UNLIKELY(!prefix)) {
        return unexpected{ std::move(prefix).error() };
    }

    if (prefix->first_unresolved == path.end()) {
        return pin_directory_at(prefix->fd.ref(), ".");
    }

    // An unresolved ".." must fail before the first mkdirat leaves a partial tree.
    auto next_name = prefix->first_unresolved;
    if (UNLIKELY(std::any_of(next_name, path.end(), [](const std::filesystem::path &name) noexcept {
            return name.native() == "..";
        }))) {
        return unexpected{ std::make_error_code(std::errc::no_such_file_or_directory) };
    }

    auto current = std::move(prefix->fd);
    const std::filesystem::path dot{ "." };
    while (true) {
        const auto &name = next_name->empty() ? dot : *next_name;
        const auto parent = current.ref();

        auto created = os::mkdirat(parent, name, perms);
        if (UNLIKELY(!created && created.error() != std::errc::file_exists)) {
            return unexpected{ std::move(created).error() };
        }

        auto child_dir = pin_directory_at(parent, name, open_flag::no_follow);
        if (UNLIKELY(!child_dir)) {
            return unexpected{ std::move(child_dir).error() };
        }

        if (++next_name == path.end()) {
            return child_dir;
        }

        current = std::move(*child_dir).into_fd();
    }
}

auto rootfs::create_file(const std::filesystem::path &path,
                         utils::bitflags<open_flag> flags,
                         std::filesystem::perms perm) const -> os::Result<os::file_descriptor>
{
    assert(valid());

    if (UNLIKELY(path.empty())) {
        return unexpected{ std::make_error_code(std::errc::no_such_file_or_directory) };
    }

    // O_TMPFILE includes O_DIRECTORY, so testing for any shared bit is insufficient.
    if (flags.contains(open_flag::tmpfile)) {
        if (auto valid = reject_embedded_nul(path); UNLIKELY(!valid)) {
            return unexpected{ valid.error() };
        }

        const open_option options{ flags | open_flag::cloexec, access_mode::read_write };
        return pin_path({ fd_, proc_ }, path, lookup_mode::follow_final_symlink)
          .and_then([options, perm](const os::file_descriptor &dir) {
              return os::openat(dir.ref(), ".", options, perm);
          });
    }

    if (UNLIKELY(flags.contains(open_flag::directory) || has_trailing_slash(path))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const open_option options{ flags | open_flag::create | open_flag::no_follow | open_flag::cloexec
                                 | open_flag::no_ctty,
                               access_mode::read_write };
    return resolve_parent({ fd_, proc_ }, path)
      .and_then([options, perm](const resolved_parent &parent) {
          return os::openat(parent.dir.ref(), parent.name, options, perm);
      });
}

auto rootfs::create(const std::filesystem::path &path, const entry_spec &entry) const noexcept
  -> os::Result<void>
{
    assert(valid());

    if (UNLIKELY(has_trailing_slash(path))) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    auto parent_res = resolve_parent({ fd_, proc_ }, path);
    if (UNLIKELY(!parent_res)) {
        return unexpected{ std::move(parent_res).error() };
    }

    auto dir = parent_res->dir.ref();
    const auto &name = parent_res->name;

    return std::visit(
      utils::Overload{
        [&](const symlink_spec &spec) -> os::Result<void> {
            return reject_embedded_nul(spec.target).and_then([&]() noexcept {
                return os::symlinkat(spec.target, dir, name);
            });
        },
        [&](const hardlink_spec &spec) -> os::Result<void> {
            if (UNLIKELY(has_trailing_slash(spec.target))) {
                return unexpected{ std::make_error_code(std::errc::invalid_argument) };
            }

            return resolve_parent({ fd_, proc_ }, spec.target)
              .and_then([dir, &name](const resolved_parent &target) {
                  return os::linkat(target.dir.ref(), target.name, dir, name);
              });
        },
        [&](const fifo_spec &spec) -> os::Result<void> {
            return os::mknodat(dir, name, std::filesystem::file_type::fifo, spec.mode, 0);
        },
        [&](const character_device_spec &spec) -> os::Result<void> {
            return os::mknodat(dir,
                               name,
                               std::filesystem::file_type::character,
                               spec.mode,
                               spec.dev);
        },
        [&](const block_device_spec &spec) -> os::Result<void> {
            return os::mknodat(dir, name, std::filesystem::file_type::block, spec.mode, spec.dev);
        },
      },
      entry);
}

namespace {

// Keep the slash on the leaf so the kernel checks the entry it actually modifies.
auto resolve_rename_operand(lookup_scope scope, const std::filesystem::path &path)
  -> Result<resolved_parent>
{
    if (!has_trailing_slash(path)) {
        return resolve_parent(scope, path);
    }

    return resolve_parent(scope, path.parent_path()).transform([](resolved_parent parent) {
        parent.name.push_back('/');
        return parent;
    });
}

} // namespace

auto rootfs::rename(const std::filesystem::path &source,
                    const std::filesystem::path &destination,
                    os::sys::rename_flag flag) const noexcept -> os::Result<void>
{
    assert(valid());

    const lookup_scope scope{ fd_, proc_ };
    const auto from = resolve_rename_operand(scope, source);
    if (UNLIKELY(!from)) {
        return unexpected{ from.error() };
    }

    return resolve_rename_operand(scope, destination)
      .and_then([&from, flag](const resolved_parent &to) {
          return os::renameat2(from->dir.ref(), from->name, to.dir.ref(), to.name, flag);
      });
}

namespace {

auto unlink_path(lookup_scope scope, const std::filesystem::path &path, at_flag flag) noexcept
  -> Result<void>
{
    const auto clean = strip_trailing_slashes(path);
    if (clean.empty()) {
        if (UNLIKELY(path.empty())) {
            return unexpected{ std::make_error_code(std::errc::no_such_file_or_directory) };
        }

        return os::unlinkat(scope.root.get(), ".", flag);
    }

    if (has_trailing_dot_or_dotdot(clean)) {
        if (auto valid = reject_embedded_nul(clean); UNLIKELY(!valid)) {
            return unexpected{ valid.error() };
        }

        // Let unlinkat reject the literal "." or ".." without resolving its referent.
        return pin_directory_prefix(scope, clean.parent_path())
          .and_then([&clean, flag](const os::file_descriptor &parent) {
              return os::unlinkat(parent.ref(), clean.filename(), flag);
          });
    }

    return resolve_parent(scope, clean)
      .and_then([flag, trailing = has_trailing_slash(path)](resolved_parent parent) {
          if (trailing) {
              parent.name.push_back('/');
          }

          return os::unlinkat(parent.dir.ref(), parent.name, flag);
      });
}

enum class removal_step : std::uint8_t { file_or_directory, directory_only, retry_directory };

struct removal_frame
{
    explicit removal_frame(os::file_descriptor parent,
                           removal_step first = removal_step::file_or_directory) noexcept
        : dir{ std::move(parent) }
        , next{ first }
    {
    }

    os::file_descriptor dir;
    std::vector<std::string> names;
    removal_step next;

    auto remove_entry(const std::filesystem::path &name) noexcept -> Result<void>
    {
        if (next == removal_step::file_or_directory) {
            auto removed = os::unlinkat(dir.ref(), name, at_flag::none);
            if (removed || removed.error() != std::errc::is_a_directory) {
                return removed;
            }

            next = removal_step::directory_only;
        }

        return os::unlinkat(dir.ref(), name, at_flag::remove_dir);
    }

    [[nodiscard]] auto can_descend(std::error_code error) const noexcept -> bool
    {
        // Never rescan after a concurrent insertion or descend on a permission failure.
        return next == removal_step::directory_only
          && (error == std::errc::directory_not_empty || error == std::errc::file_exists);
    }

    void finish_entry() noexcept
    {
        names.pop_back();
        next = removal_step::file_or_directory;
    }
};

auto read_children(removal_frame &frame, utils::span<std::byte> buffer) noexcept -> Result<void>
{
    os::directory_reader reader{ frame.dir.ref(), buffer };
    while (true) {
        auto next = reader.next();
        if (UNLIKELY(!next)) {
            return unexpected{ next.error() };
        }

        if (!next->has_value()) {
            return { };
        }

        const auto name = next->value().name();
        if (name != "." && name != "..") {
            frame.names.emplace_back(name);
        }
    }
}

auto remove_tree(resolved_parent root, removal_step first) noexcept -> Result<void>
{
    std::vector<removal_frame> stack;
    stack.emplace_back(std::move(root.dir), first);
    stack.back().names.push_back(std::move(root.name));
    auto buffer = std::make_unique<std::array<std::byte, 32768>>();

    while (!stack.empty()) {
        auto &frame = stack.back();
        if (frame.names.empty()) {
            stack.pop_back();
            continue;
        }

        const std::filesystem::path name{ frame.names.back() };
        const auto removed = frame.remove_entry(name);
        if (removed || removed.error() == std::errc::no_such_file_or_directory) {
            frame.finish_entry();
            continue;
        }

        if (UNLIKELY(!frame.can_descend(removed.error()))) {
            return unexpected{ removed.error() };
        }

        constexpr open_option options{ open_flag::directory | open_flag::cloexec
                                         | open_flag::no_follow,
                                       access_mode::read_only };
        auto child = os::openat(frame.dir.ref(), name, options);
        if (UNLIKELY(!child)) {
            if (UNLIKELY(child.error() != std::errc::no_such_file_or_directory)) {
                return unexpected{ child.error() };
            }

            frame.finish_entry();
            continue;
        }

        // Retrying as a file could unlink a replacement after the directory was scanned.
        frame.next = removal_step::retry_directory;
        auto &children = stack.emplace_back(std::move(*child));
        if (auto read = read_children(children, *buffer); UNLIKELY(!read)) {
            return read;
        }
    }

    return { };
}

} // namespace

auto rootfs::remove_file(const std::filesystem::path &path) const noexcept -> os::Result<void>
{
    assert(valid());
    return unlink_path({ fd_, proc_ }, path, at_flag::none);
}

auto rootfs::remove_directory(const std::filesystem::path &path) const noexcept -> os::Result<void>
{
    assert(valid());
    return unlink_path({ fd_, proc_ }, path, at_flag::remove_dir);
}

auto rootfs::remove_all(const std::filesystem::path &path) const noexcept -> os::Result<void>
{
    assert(valid());

    const auto clean = strip_trailing_slashes(path);
    if (UNLIKELY(clean.empty())) {
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const auto first =
      has_trailing_slash(path) ? removal_step::directory_only : removal_step::file_or_directory;
    return resolve_parent({ fd_, proc_ }, clean).and_then([first](resolved_parent root) noexcept {
        return remove_tree(std::move(root), first);
    });
}

} // namespace linyaps_box::infra
