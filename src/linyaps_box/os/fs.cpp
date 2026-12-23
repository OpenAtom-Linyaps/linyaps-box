// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/os/fs.h"

#include "linyaps_box/os/syscall_nr.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/format.h>
#include <sys/syscall.h>

#include <sys/stat.h>

#ifdef LINYAPS_BOX_HAVE_OPENAT2_H
#  include <linux/openat2.h>
#endif

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#include <dirent.h>
#include <unistd.h>

namespace linyaps_box::os {

namespace {

// struct linux_dirent64 {
//   ino64_t        d_ino;    /* 64-bit inode number */
//   loff_t         d_off;    /* Not an offset; see getdents() */
//   unsigned short d_reclen; /* Size of this dirent */
//   unsigned char  d_type;   /* File type */
//   char           d_name[]; /* Filename (null-terminated) */
// };

// we don't use the kernel's dirent struct directly because it has a flexible array member, which is
// not standard C++ and can cause issues with alignment and copying.
// Instead, we define our own struct that matches the layout of linux_dirent64 up to the d_name
// field.
struct linux_dirent64
{
    std::uint64_t d_ino;
    std::int64_t d_off;
    unsigned short d_reclen;
    unsigned char d_type;
};

constexpr auto dirent_name_offset = offsetof(linux_dirent64, d_type) + 1;

auto to_dir_entry_file_type(unsigned char d_type) noexcept -> std::filesystem::file_type
{
    switch (d_type) {
    case DT_REG:
        return std::filesystem::file_type::regular;
    case DT_DIR:
        return std::filesystem::file_type::directory;
    case DT_LNK:
        return std::filesystem::file_type::symlink;
    case DT_BLK:
        return std::filesystem::file_type::block;
    case DT_CHR:
        return std::filesystem::file_type::character;
    case DT_FIFO:
        return std::filesystem::file_type::fifo;
    case DT_SOCK:
        return std::filesystem::file_type::socket;
    case DT_UNKNOWN:
    default:
        return std::filesystem::file_type::unknown;
    }
}

auto getdents64(os::file_descriptor_ref fd, utils::span<std::byte> buf) noexcept
  -> Result<std::size_t>
{
    // Use the syscall directly to support glibc before 2.30.
    while (true) {
        const auto ret = ::syscall(__NR_getdents64, fd.get(), buf.data(), buf.size());
        if (LIKELY(ret >= 0)) {
            return static_cast<std::size_t>(ret);
        }

        if (errno == EINTR) {
            continue;
        }

        return unexpected{ make_error_code(errno) };
    }
}

} // namespace

namespace sys {
auto open_option::from_raw(unsigned int raw) noexcept -> Result<open_option>
{
    auto mode{ access_mode::read_only };
    if ((raw & O_PATH) != 0) {
        mode = access_mode::path;
    } else {
        const auto val{ raw & acc_mask };
        switch (val) {
        case O_RDONLY: {
            mode = access_mode::read_only;
        } break;
        case O_WRONLY: {
            mode = access_mode::write_only;
        } break;
        case O_RDWR: {
            mode = access_mode::read_write;
        } break;
        default:
            return unexpected(std::make_error_code(std::errc::invalid_argument));
        }
    }

    const auto flag = open_flag(
      (mode == access_mode::path) ? (raw & ~static_cast<unsigned int>(O_PATH)) : (raw & ~acc_mask));
    return open_option(flag, mode);
}
} // namespace sys

auto dirfd::adopt(file_descriptor handle) noexcept -> Result<dirfd>
{
    if (UNLIKELY(!handle.valid())) {
        return unexpected{ make_error_code(EBADF) };
    }

    const auto st = fstat(handle.ref());
    if (UNLIKELY(!st)) {
        return unexpected{ st.error() };
    }

    if (UNLIKELY(!S_ISDIR(st->st_mode))) {
        return unexpected{ make_error_code(ENOTDIR) };
    }

    return dirfd{ std::move(handle), trusted_tag{ } };
}

auto dirfd::duplicate(file_descriptor_ref handle) noexcept -> Result<dirfd>
{
    auto copied = fcntl_dupfd_cloexec(handle, 0);
    if (UNLIKELY(!copied)) {
        return unexpected{ copied.error() };
    }

    return adopt(std::move(*copied));
}

auto open_dir(at_base base,
              const std::filesystem::path &path,
              directory_mode mode,
              symlink_mode symlinks) noexcept -> Result<dirfd>
{
    sys::access_mode access; // NOLINT
    switch (mode) {
    case directory_mode::lookup:
        access = sys::access_mode::path;
        break;
    case directory_mode::read_only:
        access = sys::access_mode::read_only;
        break;
    default:
        return unexpected{ make_error_code(EINVAL) };
    }

    auto flags = sys::open_flag::directory | sys::open_flag::cloexec;
    switch (symlinks) {
    case symlink_mode::follow:
        break;
    case symlink_mode::no_follow:
        flags |= sys::open_flag::no_follow;
        break;
    default:
        return unexpected{ make_error_code(EINVAL) };
    }

    auto handle = openat(base, path, { flags, access });
    if (UNLIKELY(!handle)) {
        return unexpected{ handle.error() };
    }

    return dirfd{ std::move(*handle), dirfd::trusted_tag{ } };
}

auto open(const std::filesystem::path &path,
          sys::open_option opt,
          std::filesystem::perms perm) noexcept -> Result<os::file_descriptor>
{
    while (true) {
        const auto fd =
          ::open(path.c_str(), static_cast<int>(opt.to_native()), static_cast<mode_t>(perm));
        if (LIKELY(fd >= 0)) {
            return os::file_descriptor{ fd };
        }

        if (UNLIKELY(errno == EINTR)) {
            continue;
        }

        return unexpected{ make_error_code(errno) };
    }
}

auto openat(at_base dirfd,
            const std::filesystem::path &path,
            sys::open_option opt,
            std::filesystem::perms perm) noexcept -> Result<os::file_descriptor>
{
    while (true) {
        const auto fd = ::openat(dirfd.get(),
                                 path.c_str(),
                                 static_cast<int>(opt.to_native()),
                                 static_cast<mode_t>(perm));
        if (LIKELY(fd >= 0)) {
            return os::file_descriptor{ fd };
        }

        if (UNLIKELY(errno == EINTR)) {
            continue;
        }

        return unexpected{ make_error_code(errno) };
    }
}

#if defined(O_LARGEFILE) && (O_LARGEFILE != 0)
static_assert((sys::open_how{ sys::open_option{ sys::open_flag::none, sys::access_mode::read_only },
                              std::filesystem::perms::none,
                              utils::bitflags<sys::openat2_resolve>{ } }
                 .native_flags()
               & static_cast<std::uint64_t>(O_LARGEFILE))
                != 0,
              "openat2 must request O_LARGEFILE on descriptors opened for I/O");
static_assert((sys::open_how{ sys::open_option{ sys::open_flag::none, sys::access_mode::path },
                              std::filesystem::perms::none,
                              utils::bitflags<sys::openat2_resolve>{ } }
                 .native_flags()
               & static_cast<std::uint64_t>(O_LARGEFILE))
                == 0,
              "O_PATH must not carry O_LARGEFILE (openat2 rejects it with EINVAL)");
#endif

auto openat2(at_base dirfd, const std::filesystem::path &path, const sys::open_how &how) noexcept
  -> Result<os::file_descriptor>
{
    struct
    {
        uint64_t flags;
        uint64_t mode;
        uint64_t resolve;
    } linux_open_how{
        how.native_flags(),
        static_cast<uint64_t>(how.perms),
        how.resolve.to_raw(),
    };

    constexpr auto scoped_resolve = sys::openat2_resolve::in_root | sys::openat2_resolve::beneath;

    // EAGAIN can be produced spuriously by concurrent renames or mount changes
    // anywhere on the system. libpathrs, runc and crun all use a budget of 128
    // attempts, so keep the same order of magnitude and a hard bound.
    constexpr unsigned max_eagain_retries = 128;
    auto eagain_retries_left = max_eagain_retries;

    while (true) {
        const auto fd = static_cast<int>(::syscall(nr_openat2,
                                                   dirfd.get(),
                                                   path.c_str(),
                                                   &linux_open_how,
                                                   sizeof(linux_open_how)));
        if (LIKELY(fd >= 0)) {
            return os::file_descriptor{ fd };
        }

        const int error = errno;
        if (error == EINTR) {
            continue;
        }

        // O_NONBLOCK can signal a conflicting file lease, preserve it for the
        // caller instead of retrying.
        if (error == EAGAIN && eagain_retries_left > 0 && how.resolve.intersects(scoped_resolve)
            && !how.opt.flags().contains(sys::open_flag::non_block)) {
            --eagain_retries_left;
            continue;
        }

        return unexpected{ make_error_code(error) };
    }
}

auto probe_openat2() noexcept -> bool
{
    // Make a minimal probe, an absolute path ignores the base and does not
    // depend on cwd access or permissions. O_PATH requires no read permission.
    constexpr sys::open_how probe_options{
        { sys::open_flag::cloexec, sys::access_mode::path },
        std::filesystem::perms::none,
        sys::openat2_resolve::no_magic_links | sys::openat2_resolve::in_root,
    };

    return openat2(at_base::cwd(), "/", probe_options).has_value();
}

auto directory_reader::next() noexcept -> Result<std::optional<dir_entry_view>>
{
    if (exhausted_) {
        return std::nullopt;
    }

    if (pos_ == filled_) {
        if (UNLIKELY(buffer_.empty())) {
            return unexpected{ std::make_error_code(std::errc::invalid_argument) };
        }

        auto n = getdents64(fd_, buffer_);
        if (UNLIKELY(!n)) {
            return unexpected{ n.error() };
        }

        if (*n == 0) {
            exhausted_ = true;
            return std::nullopt;
        }

        pos_ = 0;
        filled_ = *n;
    }

    const auto *record = buffer_.data() + pos_;
    linux_dirent64 raw; // NOLINT
    std::memcpy(&raw, record, dirent_name_offset);
    const char *name_ptr = reinterpret_cast<const char *>(record) + dirent_name_offset; // NOLINT

    pos_ += raw.d_reclen;

    return dir_entry_view{ name_ptr, raw.d_ino, to_dir_entry_file_type(raw.d_type) };
}

auto unlinkat(at_base dirfd,
              const std::filesystem::path &path,
              utils::bitflags<sys::at_flag> flags) noexcept -> Result<void>
{
    if (UNLIKELY(::unlinkat(dirfd.get(), path.c_str(), flags.to_raw()) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto mkdirat(at_base dirfd, const std::filesystem::path &path, std::filesystem::perms perm) noexcept
  -> Result<void>
{
    if (UNLIKELY(::mkdirat(dirfd.get(), path.c_str(), static_cast<mode_t>(perm)) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto symlinkat(const std::filesystem::path &target,
               at_base newdirfd,
               const std::filesystem::path &linkpath) noexcept -> Result<void>
{
    if (UNLIKELY(::symlinkat(target.c_str(), newdirfd.get(), linkpath.c_str()) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto renameat2(at_base olddirfd,
               const std::filesystem::path &oldpath,
               at_base newdirfd,
               const std::filesystem::path &newpath,
               utils::bitflags<sys::rename_flag> flags) noexcept -> Result<void>
{
    if (UNLIKELY(::renameat2(olddirfd.get(),
                             oldpath.c_str(),
                             newdirfd.get(),
                             newpath.c_str(),
                             flags.to_raw())
                 < 0)) {

        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto fstat(os::file_descriptor_ref fd) noexcept -> Result<struct stat>
{
    struct stat st{ };
    if (UNLIKELY(::fstat(fd.get(), &st) < 0)) {

        return unexpected{ make_error_code(errno) };
    }

    return st;
}

auto fstatat(at_base dirfd,
             const std::filesystem::path &path,
             utils::bitflags<sys::at_flag> flags) noexcept -> Result<struct stat>
{
    struct stat st{ };
    if (UNLIKELY(::fstatat(dirfd.get(), path.c_str(), &st, flags.to_raw()) < 0)) {

        return unexpected{ make_error_code(errno) };
    }

    return st;
}

auto statx(at_base fd,
           const std::filesystem::path &path,
           utils::bitflags<sys::at_flag> flags,
           utils::bitflags<sys::statx_flag> mask) noexcept -> Result<statx_info>
{
    struct statx result{ };
    if (UNLIKELY(::statx(fd.get(), path.c_str(), flags.to_raw(), mask.to_raw(), &result) == -1)) {
        return unexpected{ make_error_code(errno) };
    }

    sys::detail::statx_layout layout{ };
    std::memcpy(&layout, &result, sizeof(layout));
    return statx_info{ layout };
}

auto readlinkat(at_base dirfd, const std::filesystem::path &path, std::size_t hint) noexcept
  -> Result<std::string>
{
    if (hint < 256) {
        std::array<char, 256> stack_buf; // NOLINT
        const auto n = ::readlinkat(dirfd.get(), path.c_str(), stack_buf.data(), stack_buf.size());
        if (LIKELY(n >= 0 && static_cast<std::size_t>(n) < stack_buf.size())) {
            stack_buf[n] = 0;

            return std::string(stack_buf.data());
        }

        if (UNLIKELY(n < 0)) {
            return unexpected{ make_error_code(errno) };
        }
    }

    auto cap = hint == 0 ? 512 : std::max(hint + 1, static_cast<std::size_t>(512));
    std::string buf;
    while (true) {
        buf.resize(cap);

        const auto n = ::readlinkat(dirfd.get(), path.c_str(), buf.data(), cap);
        if (UNLIKELY(n < 0)) {
            return unexpected{ make_error_code(errno) };
        }

        if (static_cast<std::size_t>(n) < cap) {
            buf.resize(n);
            return buf;
        }

        if (UNLIKELY(cap > std::numeric_limits<std::size_t>::max() / 2)) {
            return unexpected{ std::make_error_code(std::errc::filename_too_long) };
        }

        cap *= 2;
    }
}

auto mknodat(at_base dirfd,
             const std::filesystem::path &path,
             std::filesystem::file_type type,
             std::filesystem::perms perm,
             dev_t dev) noexcept -> Result<void>
{
    mode_t type_mask{ 0 };
    switch (type) {
    case std::filesystem::file_type::regular: {
        type_mask = S_IFREG;
    } break;
    case std::filesystem::file_type::block: {
        type_mask = S_IFBLK;
    } break;
    case std::filesystem::file_type::character: {
        type_mask = S_IFCHR;
    } break;
    case std::filesystem::file_type::fifo: {
        type_mask = S_IFIFO;
    } break;
    case std::filesystem::file_type::directory:
    case std::filesystem::file_type::symlink:
    case std::filesystem::file_type::socket:
    case std::filesystem::file_type::none:
    case std::filesystem::file_type::not_found:
    case std::filesystem::file_type::unknown:
        [[fallthrough]];
    default:
        return unexpected{ std::make_error_code(std::errc::invalid_argument) };
    }

    const mode_t mode = type_mask | static_cast<mode_t>(perm);
    if (UNLIKELY(::mknodat(dirfd.get(), path.c_str(), mode, dev) < 0)) {

        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto linkat(at_base olddirfd,
            const std::filesystem::path &oldpath,
            at_base newdirfd,
            const std::filesystem::path &newpath,
            utils::bitflags<sys::at_flag> flags) noexcept -> Result<void>
{
    if (UNLIKELY(
          ::linkat(olddirfd.get(), oldpath.c_str(), newdirfd.get(), newpath.c_str(), flags.to_raw())
          < 0)) {

        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto dup3(file_descriptor_ref source,
          file_descriptor_ref target,
          utils::bitflags<sys::open_flag> flags) noexcept -> Result<void>
{
    if (::dup3(source.get(), target.get(), static_cast<int>(flags.to_raw())) < 0) {
        return unexpected{ make_error_code(errno) };
    }
    return { };
}

auto set_nonblock(file_descriptor_ref fd, bool enabled) noexcept -> Result<void>
{
    auto option = fcntl_getfl(fd);
    if (UNLIKELY(!option)) {
        return unexpected{ option.error() };
    }

    auto flags = option->flags();
    flags.set(sys::open_flag::non_block, enabled);
    return fcntl_setfl(fd, flags);
}

auto proc_path(file_descriptor_ref fd) -> std::filesystem::path
{
    return fmt::format("/proc/self/fd/{}", fd);
}

auto current_path(file_descriptor_ref fd) -> std::filesystem::path
{
    return throw_if_error(readlinkat(at_base::cwd(), proc_path(fd)));
}

auto fcntl_dupfd(os::file_descriptor_ref fd, int newfd) noexcept -> Result<os::file_descriptor>
{
    const auto ret = ::fcntl(fd.get(), F_DUPFD, newfd);
    if (UNLIKELY(ret < 0)) {
        return unexpected(make_error_code(errno));
    }

    return os::file_descriptor{ ret };
}

auto fcntl_dupfd_cloexec(os::file_descriptor_ref fd, int newfd) noexcept
  -> Result<os::file_descriptor>
{
    const auto ret = ::fcntl(fd.get(), F_DUPFD_CLOEXEC, newfd);
    if (UNLIKELY(ret < 0)) {
        return unexpected(make_error_code(errno));
    }

    return os::file_descriptor{ ret };
}

auto fcntl_setfl(os::file_descriptor_ref fd, utils::bitflags<sys::open_flag> flag) noexcept
  -> Result<void>
{
    if (UNLIKELY(::fcntl(fd.get(), F_SETFL, flag.to_raw()) < 0)) {
        return unexpected(make_error_code(errno));
    }

    return { };
}

auto fcntl_getfl(os::file_descriptor_ref fd) noexcept -> Result<sys::open_option>
{
    const auto ret = ::fcntl(fd.get(), F_GETFL);
    if (UNLIKELY(ret < 0)) {
        return unexpected(make_error_code(errno));
    }

    return sys::open_option::from_raw(ret);
}

auto fcntl_setfd(os::file_descriptor_ref fd, utils::bitflags<sys::fd_flag> flag) noexcept
  -> Result<void>
{
    if (UNLIKELY(::fcntl(fd.get(), F_SETFD, flag.to_raw()) < 0)) {

        return unexpected(make_error_code(errno));
    }

    return { };
}

auto fcntl_getfd(os::file_descriptor_ref fd) noexcept -> Result<sys::fd_flag>
{
    auto ret = ::fcntl(fd.get(), F_GETFD);
    if (UNLIKELY(ret < 0)) {
        return unexpected(make_error_code(errno));
    }

    return sys::fd_flag(ret);
}

auto fstatfs(os::file_descriptor_ref fd) noexcept -> Result<struct statfs>
{
    struct statfs sf{ };
    if (UNLIKELY(::fstatfs(fd.get(), &sf) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return sf;
}

auto fchmod(os::file_descriptor_ref fd, std::filesystem::perms perm) noexcept -> Result<void>
{
    while (true) {
        if (UNLIKELY(::fchmod(fd.get(), static_cast<mode_t>(perm)) < 0)) {
            if (errno == EINTR) {
                continue;
            }

            return unexpected{ make_error_code(errno) };
        }

        return { };
    }
}

auto fchmodat(at_base dirfd,
              const std::filesystem::path &path,
              std::filesystem::perms perm,
              utils::bitflags<sys::at_flag> flags) noexcept -> Result<void>
{
    while (true) {
        if (UNLIKELY(
              ::fchmodat(dirfd.get(), path.c_str(), static_cast<mode_t>(perm), flags.to_raw())
              < 0)) {
            if (errno == EINTR) {
                continue;
            }

            return unexpected{ make_error_code(errno) };
        }

        return { };
    }
}

[[nodiscard]] auto fchown(os::file_descriptor_ref fd, uid_t owner, gid_t group) noexcept
  -> Result<void>
{
    while (true) {
        if (UNLIKELY(::fchown(fd.get(), owner, group) < 0)) {
            if (errno == EINTR) {
                continue;
            }

            return unexpected{ make_error_code(errno) };
        }

        return { };
    }
}

[[nodiscard]] auto fchownat(at_base dirfd,
                            const std::filesystem::path &path,
                            uid_t owner,
                            gid_t group,
                            utils::bitflags<sys::at_flag> flags) noexcept -> Result<void>
{
    while (true) {
        if (UNLIKELY(::fchownat(dirfd.get(), path.c_str(), owner, group, flags.to_raw()) < 0)) {
            if (errno == EINTR) {
                continue;
            }

            return unexpected{ make_error_code(errno) };
        }

        return { };
    }
}

auto ftruncate(os::file_descriptor_ref fd, off_t length) noexcept -> Result<void>
{
    while (true) {
        const auto ret = ::ftruncate(fd.get(), length);
        if (LIKELY(ret == 0)) {
            return { };
        }

        if (errno == EINTR) {
            continue;
        }

        return unexpected{ make_error_code(errno) };
    }
}

auto memfd_create(const std::string &name, utils::bitflags<sys::memfd_flag> flags) noexcept
  -> Result<os::file_descriptor>
{
    const auto ret = ::memfd_create(name.c_str(), flags.to_raw());
    if (UNLIKELY(ret == -1)) {
        return unexpected{ make_error_code(errno) };
    }

    return os::file_descriptor{ ret };
}

auto to_fs_file_type(mode_t val) noexcept -> std::filesystem::file_type
{
    switch (val & S_IFMT) {
    case S_IFREG:
        return std::filesystem::file_type::regular;
    case S_IFDIR:
        return std::filesystem::file_type::directory;
    case S_IFLNK:
        return std::filesystem::file_type::symlink;
    case S_IFBLK:
        return std::filesystem::file_type::block;
    case S_IFCHR:
        return std::filesystem::file_type::character;
    case S_IFIFO:
        return std::filesystem::file_type::fifo;
    case S_IFSOCK:
        return std::filesystem::file_type::socket;
    default:
        return std::filesystem::file_type::unknown;
    }
}

} // namespace linyaps_box::os
