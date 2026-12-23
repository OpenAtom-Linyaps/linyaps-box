// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/file_describer.h"
#include "linyaps_box/os/result.h"
#include "linyaps_box/utils/enum_traits.h"
#include "linyaps_box/utils/span.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/format.h>
#include <sys/statfs.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>

namespace linyaps_box::os {

constexpr auto default_dir_perm = std::filesystem::perms::owner_all
  | std::filesystem::perms::group_read | std::filesystem::perms::group_exec
  | std::filesystem::perms::others_read | std::filesystem::perms::others_exec;

constexpr auto default_file_perm = std::filesystem::perms::none;

constexpr auto default_new_file_perm = std::filesystem::perms::owner_read
  | std::filesystem::perms::owner_write | std::filesystem::perms::group_read
  | std::filesystem::perms::others_read;

namespace sys {

using open_flag_underlying = utils::shrink_macros_t<O_CREAT,
                                                    O_EXCL,
                                                    O_TRUNC,
                                                    O_APPEND,
                                                    O_NONBLOCK,
                                                    O_CLOEXEC,
                                                    O_DIRECTORY,
                                                    O_DIRECT,
                                                    O_SYNC,
                                                    O_NOFOLLOW,
                                                    O_ASYNC,
                                                    O_DSYNC,
                                                    O_NOATIME,
                                                    O_NOCTTY,
                                                    O_TMPFILE>;

enum class open_flag : open_flag_underlying {
    none = 0,
    create = O_CREAT,
    exclusive = O_EXCL,
    truncate = O_TRUNC,
    append = O_APPEND,
    non_block = O_NONBLOCK,
    cloexec = O_CLOEXEC,
    directory = O_DIRECTORY,
    direct = O_DIRECT,
    sync = O_SYNC,
    no_follow = O_NOFOLLOW,
    async = O_ASYNC,
    dsync = O_DSYNC,
    no_atime = O_NOATIME,
    no_ctty = O_NOCTTY,
    tmpfile = O_TMPFILE,
};
LINYAPS_ENABLE_BITMASK_ENUM(open_flag)
LINYAPS_REGISTER_ENUM_TABLE(open_flag,
                            16,
                            { open_flag::none, "NONE" },
                            { open_flag::tmpfile, "O_TMPFILE" },
                            { open_flag::sync, "O_SYNC" },
                            { open_flag::create, "O_CREAT" },
                            { open_flag::exclusive, "O_EXCL" },
                            { open_flag::cloexec, "O_CLOEXEC" },
                            { open_flag::truncate, "O_TRUNC" },
                            { open_flag::append, "O_APPEND" },
                            { open_flag::non_block, "O_NONBLOCK" },
                            { open_flag::directory, "O_DIRECTORY" },
                            { open_flag::no_follow, "O_NOFOLLOW" },
                            { open_flag::async, "O_ASYNC" },
                            { open_flag::direct, "O_DIRECT" },
                            { open_flag::dsync, "O_DSYNC" },
                            { open_flag::no_atime, "O_NOATIME" },
                            { open_flag::no_ctty, "O_NOCTTY" })

enum class access_mode : uint32_t {
    read_only = O_RDONLY,
    write_only = O_WRONLY,
    read_write = O_RDWR,
    path = O_PATH,
};
LINYAPS_REGISTER_ENUM_TABLE(access_mode,
                            4,
                            { access_mode::read_only, "O_RDONLY" },
                            { access_mode::write_only, "O_WRONLY" },
                            { access_mode::read_write, "O_RDWR" },
                            { access_mode::path, "O_PATH" })

class open_option
{
public:
    constexpr static unsigned int acc_mask = O_ACCMODE;
    open_option() = delete;

    static auto from_raw(unsigned int raw) noexcept -> Result<open_option>;

    constexpr open_option(utils::bitflags<open_flag> flags, access_mode acc_mode) noexcept
        : flags_(flags)
        , access_mode_(acc_mode)
    {
    }

    open_option(const open_option &) noexcept = default;
    open_option(open_option &&) noexcept = default;
    open_option &operator=(const open_option &) noexcept = default;
    open_option &operator=(open_option &&) noexcept = default;
    ~open_option() noexcept = default;

    [[nodiscard]] constexpr auto acc_mode() const noexcept { return access_mode_; }

    [[nodiscard]] constexpr auto flags() const noexcept { return flags_; }

    [[nodiscard]] constexpr auto to_native() const noexcept
    {
        unsigned int mode{ 0 };
        switch (access_mode_) {
        case access_mode::read_only: {
            mode |= O_RDONLY;
        } break;
        case access_mode::write_only: {
            mode |= O_WRONLY;
        } break;
        case access_mode::read_write: {
            mode |= O_RDWR;
        } break;
        case access_mode::path: {
            mode |= O_PATH;
        } break;
        default:
            mode |= 0U;
        }

        return flags_.to_raw() | mode;
    }

    [[nodiscard]] constexpr explicit operator int() const noexcept
    {
        return static_cast<int>(to_native());
    }

    [[nodiscard]] constexpr explicit operator uint64_t() const noexcept
    {
        return static_cast<uint64_t>(to_native());
    }

private:
    utils::bitflags<open_flag> flags_;
    access_mode access_mode_;
};

enum class fd_flag : uint8_t {
    none = 0,
    cloexec = FD_CLOEXEC,
};
LINYAPS_ENABLE_BITMASK_ENUM(fd_flag)
LINYAPS_REGISTER_ENUM_TABLE(fd_flag,
                            2,
                            { fd_flag::none, "NONE" },
                            { fd_flag::cloexec, "FD_CLOEXEC" })

enum class at_flag : std::uint16_t {
    none = 0,
    empty_path = AT_EMPTY_PATH,
    symlink_nofollow = AT_SYMLINK_NOFOLLOW,
    remove_dir = AT_REMOVEDIR,
};
LINYAPS_ENABLE_BITMASK_ENUM(at_flag)
LINYAPS_REGISTER_ENUM_TABLE(at_flag,
                            4,
                            { at_flag::none, "NONE" },
                            { at_flag::empty_path, "AT_EMPTY_PATH" },
                            { at_flag::symlink_nofollow, "AT_SYMLINK_NOFOLLOW" },
                            { at_flag::remove_dir, "AT_REMOVEDIR" })

enum class rename_flag : std::uint8_t {
    none = 0,
    exchange = RENAME_EXCHANGE,
    noreplace = RENAME_NOREPLACE,
    whiteout = RENAME_WHITEOUT,
};
LINYAPS_ENABLE_BITMASK_ENUM(rename_flag)
LINYAPS_REGISTER_ENUM_TABLE(rename_flag,
                            4,
                            { rename_flag::none, "NONE" },
                            { rename_flag::exchange, "RENAME_EXCHANGE" },
                            { rename_flag::noreplace, "RENAME_NOREPLACE" },
                            { rename_flag::whiteout, "RENAME_WHITEOUT" })

enum class openat2_resolve : std::uint64_t { // NOLINT
    none = 0,

    no_xdev =
#ifdef RESOLVE_NO_XDEV
      RESOLVE_NO_XDEV
#else
      0x01
#endif
    ,

    no_magic_links =
#ifdef RESOLVE_NO_MAGICLINKS
      RESOLVE_NO_MAGICLINKS
#else
      0x02
#endif
    ,

    no_symlinks =
#ifdef RESOLVE_NO_SYMLINKS
      RESOLVE_NO_SYMLINKS
#else
      0x04
#endif
    ,

    beneath =
#ifdef RESOLVE_BENEATH
      RESOLVE_BENEATH
#else
      0x08
#endif
    ,

    in_root =
#ifdef RESOLVE_IN_ROOT
      RESOLVE_IN_ROOT
#else
      0x10
#endif
    ,

    // we couldn't stimulate RESOLVE_CACHED in userspace
};
LINYAPS_ENABLE_BITMASK_ENUM(openat2_resolve)
LINYAPS_REGISTER_ENUM_TABLE(openat2_resolve,
                            5,
                            { openat2_resolve::no_xdev, "RESOLVE_NO_XDEV" },
                            { openat2_resolve::no_magic_links, "RESOLVE_NO_MAGICLINKS" },
                            { openat2_resolve::no_symlinks, "RESOLVE_NO_SYMLINKS" },
                            { openat2_resolve::beneath, "RESOLVE_BENEATH" },
                            { openat2_resolve::in_root, "RESOLVE_IN_ROOT" })

struct open_how
{
    open_option opt;
    std::filesystem::perms perms;
    utils::bitflags<openat2_resolve> resolve;

    [[nodiscard]] constexpr auto native_flags() const noexcept -> std::uint64_t
    {
        auto flags = static_cast<std::uint64_t>(opt);
#if defined(O_LARGEFILE) && (O_LARGEFILE != 0)
        if ((flags & static_cast<std::uint64_t>(O_PATH)) == 0) {
            flags |= static_cast<std::uint64_t>(O_LARGEFILE);
        }
#endif
        return flags;
    }
};

enum class memfd_flag : std::uint8_t {
    cloexec = MFD_CLOEXEC,
    allow_sealing = MFD_ALLOW_SEALING,
    hugetlb = MFD_HUGETLB,
};
LINYAPS_ENABLE_BITMASK_ENUM(memfd_flag)
LINYAPS_REGISTER_ENUM_TABLE(memfd_flag,
                            3,
                            { memfd_flag::cloexec, "MFD_CLOEXEC" },
                            { memfd_flag::allow_sealing, "MFD_ALLOW_SEALING" },
                            { memfd_flag::hugetlb, "MFD_HUGETLB" })

enum class statx_flag : std::uint32_t {
    mnt_id =
#ifdef STATX_MNT_ID
      STATX_MNT_ID
#else
      0x00001000U
#endif
    ,

    mnt_id_unique =
#ifdef STATX_MNT_ID_UNIQUE
      STATX_MNT_ID_UNIQUE
#else
      0x00004000U
#endif
    ,
};
LINYAPS_ENABLE_BITMASK_ENUM(statx_flag)
LINYAPS_REGISTER_ENUM_TABLE(statx_flag,
                            2,
                            { statx_flag::mnt_id, "STATX_MNT_ID" },
                            { statx_flag::mnt_id_unique, "STATX_MNT_ID_UNIQUE" })

struct statx_timestamp
{
    std::int64_t tv_sec;
    std::uint32_t tv_nsec;
    std::int32_t reserved;
};

namespace detail {

using native_statx = struct ::statx;
using native_statx_timestamp = struct ::statx_timestamp;

struct statx_layout
{
    std::uint32_t mask;
    std::uint32_t blksize;
    std::uint64_t attributes;
    std::uint32_t nlink;
    std::uint32_t uid;
    std::uint32_t gid;
    std::uint16_t mode;
    std::uint16_t spare0;
    std::uint64_t ino;
    std::uint64_t size;
    std::uint64_t blocks;
    std::uint64_t attributes_mask;
    statx_timestamp atime;
    statx_timestamp btime;
    statx_timestamp ctime;
    statx_timestamp mtime;
    std::uint32_t rdev_major;
    std::uint32_t rdev_minor;
    std::uint32_t dev_major;
    std::uint32_t dev_minor;
    std::uint64_t mnt_id;
    std::uint64_t spare[13];
};

} // namespace detail

// Layout is the stable Linux UAPI prefix
static_assert(std::is_trivially_copyable_v<detail::statx_layout>);
static_assert(std::is_standard_layout_v<detail::statx_layout>);
static_assert(sizeof(detail::statx_layout) == 256);
static_assert(sizeof(detail::native_statx) == sizeof(detail::statx_layout));
static_assert(sizeof(statx_timestamp) == sizeof(detail::native_statx_timestamp));
static_assert(offsetof(statx_timestamp, tv_sec)
              == offsetof(detail::native_statx_timestamp, tv_sec));
static_assert(offsetof(statx_timestamp, tv_nsec)
              == offsetof(detail::native_statx_timestamp, tv_nsec));
static_assert(offsetof(detail::statx_layout, mask) == offsetof(detail::native_statx, stx_mask));
static_assert(offsetof(detail::statx_layout, blksize)
              == offsetof(detail::native_statx, stx_blksize));
static_assert(offsetof(detail::statx_layout, attributes)
              == offsetof(detail::native_statx, stx_attributes));
static_assert(offsetof(detail::statx_layout, nlink) == offsetof(detail::native_statx, stx_nlink));
static_assert(offsetof(detail::statx_layout, uid) == offsetof(detail::native_statx, stx_uid));
static_assert(offsetof(detail::statx_layout, gid) == offsetof(detail::native_statx, stx_gid));
static_assert(offsetof(detail::statx_layout, mode) == offsetof(detail::native_statx, stx_mode));
static_assert(offsetof(detail::statx_layout, ino) == offsetof(detail::native_statx, stx_ino));
static_assert(offsetof(detail::statx_layout, size) == offsetof(detail::native_statx, stx_size));
static_assert(offsetof(detail::statx_layout, blocks) == offsetof(detail::native_statx, stx_blocks));
static_assert(offsetof(detail::statx_layout, attributes_mask)
              == offsetof(detail::native_statx, stx_attributes_mask));
static_assert(offsetof(detail::statx_layout, atime) == offsetof(detail::native_statx, stx_atime));
static_assert(offsetof(detail::statx_layout, btime) == offsetof(detail::native_statx, stx_btime));
static_assert(offsetof(detail::statx_layout, ctime) == offsetof(detail::native_statx, stx_ctime));
static_assert(offsetof(detail::statx_layout, mtime) == offsetof(detail::native_statx, stx_mtime));
static_assert(offsetof(detail::statx_layout, rdev_major)
              == offsetof(detail::native_statx, stx_rdev_major));
static_assert(offsetof(detail::statx_layout, rdev_minor)
              == offsetof(detail::native_statx, stx_rdev_minor));
static_assert(offsetof(detail::statx_layout, dev_major)
              == offsetof(detail::native_statx, stx_dev_major));
static_assert(offsetof(detail::statx_layout, dev_minor)
              == offsetof(detail::native_statx, stx_dev_minor));
static_assert(offsetof(detail::statx_layout, mnt_id) == 0x90);
#ifdef STATX_MNT_ID
static_assert(offsetof(detail::statx_layout, mnt_id) == offsetof(detail::native_statx, stx_mnt_id));
#endif

} // namespace sys

class at_base;

enum class directory_mode : uint8_t { lookup, read_only };

enum class symlink_mode : uint8_t { follow, no_follow };

class dirfd
{
public:
    [[nodiscard]] static auto adopt(file_descriptor handle) noexcept -> Result<dirfd>;

    [[nodiscard]] static auto duplicate(file_descriptor_ref handle) noexcept -> Result<dirfd>;

    dirfd(const dirfd &) = delete;
    auto operator=(const dirfd &) -> dirfd & = delete;
    dirfd(dirfd &&) noexcept = default;
    auto operator=(dirfd &&) noexcept -> dirfd & = default;
    ~dirfd() noexcept = default;

    [[nodiscard]] auto valid() const & noexcept -> bool { return handle_.valid(); }

    [[nodiscard]] auto valid() const && = delete;

    [[nodiscard]] auto get() const & noexcept -> int { return handle_.get(); }

    [[nodiscard]] auto get() const && = delete;

    [[nodiscard]] auto ref() const & -> file_descriptor_ref { return handle_.ref(); }

    [[nodiscard]] auto ref() const && = delete;

    [[nodiscard]] auto into_fd() && noexcept -> file_descriptor { return std::move(handle_); }

private:
    struct trusted_tag
    {
    };

    dirfd(file_descriptor handle, [[maybe_unused]] trusted_tag tag) noexcept
        : handle_(std::move(handle))
    {
    }

    friend auto open_dir(at_base,
                         const std::filesystem::path &,
                         directory_mode,
                         symlink_mode) noexcept -> Result<dirfd>;
    file_descriptor handle_;
};

class at_base
{
public:
    constexpr at_base(os::file_descriptor_ref fd) noexcept // NOLINT
        : fd_(fd.get())
    {
    }

    at_base(const file_descriptor &fd) // NOLINT
        : at_base(fd.ref())
    {
    }

    at_base(const file_descriptor &&) = delete;

    at_base(const dirfd &fd) // NOLINT
        : at_base(fd.ref())
    {
    }

    at_base(const dirfd &&) = delete;

    [[nodiscard]] constexpr auto get() const noexcept -> int { return fd_; }

    [[nodiscard]] constexpr auto is_cwd() const noexcept -> bool { return fd_ == AT_FDCWD; }

    [[nodiscard]] static constexpr auto cwd() noexcept -> at_base { return at_base{ AT_FDCWD }; }

private:
    explicit constexpr at_base(int fd) noexcept
        : fd_(fd)
    {
    }

    int fd_;
};

class statx_info
{
public:
    [[nodiscard]] constexpr auto mask() const noexcept -> std::uint32_t { return raw_.mask; }

    [[nodiscard]] constexpr auto mount_id() const noexcept -> std::optional<std::uint64_t>
    {
        if ((raw_.mask & static_cast<std::uint32_t>(sys::statx_flag::mnt_id)) == 0) {
            return std::nullopt;
        }

        return raw_.mnt_id;
    }

private:
    friend auto statx(at_base,
                      const std::filesystem::path &,
                      utils::bitflags<sys::at_flag>,
                      utils::bitflags<sys::statx_flag>) noexcept -> Result<statx_info>;

    explicit constexpr statx_info(sys::detail::statx_layout raw) noexcept
        : raw_(raw)
    {
    }

    sys::detail::statx_layout raw_;
};

static_assert(std::is_trivially_copyable_v<statx_info>);
static_assert(std::is_standard_layout_v<statx_info>);
static_assert(sizeof(statx_info) == sizeof(sys::detail::statx_layout));

class dir_entry_view
{
public:
    [[nodiscard]] constexpr auto name() const noexcept -> std::string_view { return name_; }

    [[nodiscard]] constexpr auto inode() const noexcept -> uint64_t { return inode_; }

    [[nodiscard]] constexpr auto type() const noexcept -> std::filesystem::file_type
    {
        return type_;
    }

private:
    friend class directory_reader;

    constexpr dir_entry_view(std::string_view name,
                             uint64_t inode,
                             std::filesystem::file_type type) noexcept
        : name_(name)
        , inode_(inode)
        , type_(type)
    {
    }

    std::string_view name_;
    uint64_t inode_;
    std::filesystem::file_type type_;
};

class directory_reader
{
public:
    directory_reader(os::file_descriptor_ref fd, utils::span<std::byte> buffer) noexcept
        : buffer_(buffer)
        , fd_(fd)
    {
    }

    ~directory_reader() = default;
    directory_reader(const directory_reader &) = delete;
    auto operator=(const directory_reader &) -> directory_reader & = delete;
    directory_reader(directory_reader &&) = delete;
    auto operator=(directory_reader &&) -> directory_reader & = delete;

    // Returns an entry (including "." and ".."), nullopt at exhausted, or an error.
    // The returned name is only guaranteed valid until the next call to next().
    [[nodiscard]] auto next() noexcept -> Result<std::optional<dir_entry_view>>;

private:
    utils::span<std::byte> buffer_;
    std::size_t pos_{ 0 };
    std::size_t filled_{ 0 };
    os::file_descriptor_ref fd_;
    bool exhausted_{ false };
};

[[nodiscard]] auto open_dir(at_base base,
                            const std::filesystem::path &path,
                            directory_mode mode = directory_mode::lookup,
                            symlink_mode symlinks = symlink_mode::follow) noexcept -> Result<dirfd>;

[[nodiscard]] auto open(const std::filesystem::path &path,
                        sys::open_option opt,
                        std::filesystem::perms perm = default_file_perm) noexcept
  -> Result<os::file_descriptor>;

[[nodiscard]] auto openat(at_base dirfd,
                          const std::filesystem::path &path,
                          sys::open_option opt,
                          std::filesystem::perms perm = default_file_perm) noexcept
  -> Result<os::file_descriptor>;

[[nodiscard]] auto openat2(at_base dirfd,
                           const std::filesystem::path &path,
                           const sys::open_how &how) noexcept -> Result<os::file_descriptor>;

[[nodiscard]] auto probe_openat2() noexcept -> bool;

[[nodiscard]] auto unlinkat(at_base dirfd,
                            const std::filesystem::path &path,
                            utils::bitflags<sys::at_flag> flags = sys::at_flag::none) noexcept
  -> Result<void>;

[[nodiscard]] auto mkdirat(at_base dirfd,
                           const std::filesystem::path &path,
                           std::filesystem::perms perm = default_dir_perm) noexcept -> Result<void>;

[[nodiscard]] auto symlinkat(const std::filesystem::path &target,
                             at_base dirfd,
                             const std::filesystem::path &linkpath) noexcept -> Result<void>;

[[nodiscard]] auto renameat2(
  at_base olddirfd,
  const std::filesystem::path &oldpath,
  at_base newdirfd,
  const std::filesystem::path &newpath,
  utils::bitflags<sys::rename_flag> flags = sys::rename_flag::none) noexcept -> Result<void>;

[[nodiscard]] auto fstat(os::file_descriptor_ref fd) noexcept -> Result<struct stat>;

[[nodiscard]] auto fstatat(at_base dirfd,
                           const std::filesystem::path &path,
                           utils::bitflags<sys::at_flag> flags = sys::at_flag::none) noexcept
  -> Result<struct stat>;

[[nodiscard]] auto readlinkat(at_base dirfd,
                              const std::filesystem::path &path,
                              std::size_t hint = 0) noexcept -> Result<std::string>;

[[nodiscard]] auto mknodat(at_base dirfd,
                           const std::filesystem::path &path,
                           std::filesystem::file_type type,
                           std::filesystem::perms perm,
                           dev_t dev) noexcept -> Result<void>;

[[nodiscard]] auto linkat(at_base olddirfd,
                          const std::filesystem::path &oldpath,
                          at_base newdirfd,
                          const std::filesystem::path &newpath,
                          utils::bitflags<sys::at_flag> flags = sys::at_flag::none) noexcept
  -> Result<void>;

[[nodiscard]] auto dup3(file_descriptor_ref source,
                        file_descriptor_ref target,
                        utils::bitflags<sys::open_flag> flags = sys::open_flag::none) noexcept
  -> Result<void>;

[[nodiscard]] auto set_nonblock(file_descriptor_ref fd, bool enabled) noexcept -> Result<void>;

// Legacy procfs path helpers.
[[nodiscard]] auto proc_path(file_descriptor_ref fd) -> std::filesystem::path;

// TODO: migrate to infra::profs
[[nodiscard]] auto current_path(file_descriptor_ref fd) -> std::filesystem::path;

[[nodiscard]] auto fcntl_dupfd(os::file_descriptor_ref fd, int newfd) noexcept
  -> Result<os::file_descriptor>;

[[nodiscard]] auto fcntl_dupfd_cloexec(os::file_descriptor_ref fd, int newfd) noexcept
  -> Result<os::file_descriptor>;

[[nodiscard]] auto fcntl_setfl(os::file_descriptor_ref fd,
                               utils::bitflags<sys::open_flag> flag) noexcept -> Result<void>;

[[nodiscard]] auto fcntl_getfl(os::file_descriptor_ref fd) noexcept -> Result<sys::open_option>;

[[nodiscard]] auto fcntl_setfd(os::file_descriptor_ref fd,
                               utils::bitflags<sys::fd_flag> flag) noexcept -> Result<void>;

[[nodiscard]] auto fcntl_getfd(os::file_descriptor_ref fd) noexcept -> Result<sys::fd_flag>;

[[nodiscard]] auto fstatfs(os::file_descriptor_ref fd) noexcept -> Result<struct statfs>;

[[nodiscard]] auto statx(at_base fd,
                         const std::filesystem::path &path,
                         utils::bitflags<sys::at_flag> flags,
                         utils::bitflags<sys::statx_flag> mask) noexcept -> Result<statx_info>;

[[nodiscard]] auto fchmod(os::file_descriptor_ref fd, std::filesystem::perms perm) noexcept
  -> Result<void>;

[[nodiscard]] auto fchmodat(at_base dirfd,
                            const std::filesystem::path &path,
                            std::filesystem::perms perm,
                            utils::bitflags<sys::at_flag> flags = sys::at_flag::none) noexcept
  -> Result<void>;

[[nodiscard]] auto fchown(os::file_descriptor_ref fd, uid_t owner, gid_t group) noexcept
  -> Result<void>;

[[nodiscard]] auto fchownat(
  at_base dirfd,
  const std::filesystem::path &path,
  uid_t owner,
  gid_t group,
  utils::bitflags<sys::at_flag> flags = sys::at_flag::symlink_nofollow) noexcept -> Result<void>;

[[nodiscard]] auto ftruncate(os::file_descriptor_ref fd, off_t length) noexcept -> Result<void>;

[[nodiscard]] auto memfd_create(const std::string &name,
                                utils::bitflags<sys::memfd_flag> flags) noexcept
  -> Result<os::file_descriptor>;

auto to_fs_file_type(mode_t val) noexcept -> std::filesystem::file_type;

} // namespace linyaps_box::os

template <>
struct fmt::formatter<std::filesystem::perms>
{
    enum class Presentation : uint8_t { Symbolic, Octal, Hex, Decimal };
    Presentation presentation{ Presentation::Symbolic };

    constexpr auto parse(fmt::format_parse_context &ctx)
    {
        const auto *it = ctx.begin();
        const auto *end = ctx.end();
        if (it != end && *it != '}') {
            switch (*it) {
            case 's': {
                presentation = Presentation::Symbolic;
            } break;
            case 'o': {
                presentation = Presentation::Octal;
            } break;
            case 'x': {
                presentation = Presentation::Hex;
            } break;
            case 'd': {
                presentation = Presentation::Decimal;
            } break;
            default:
                throw fmt::format_error("invalid format specifier for std::filesystem::perms");
            }

            ++it;
        }
        return it;
    }

    template <typename FormatContext>
    auto format(std::filesystem::perms p, FormatContext &ctx) const
    {
        using std::filesystem::perms;

        auto raw = fmt::underlying(p);
        if ((p & ~perms::mask) != perms::none) {
            return fmt::format_to(ctx.out(), "invalid: {}", raw);
        }

        auto val = fmt::underlying(p & perms::mask);

        switch (presentation) {
        case Presentation::Octal:
            return fmt::format_to(ctx.out(), "{:04o}", val);
        case Presentation::Hex:
            return fmt::format_to(ctx.out(), "{:#x}", val);
        case Presentation::Decimal:
            return fmt::format_to(ctx.out(), "{}", val);
        case Presentation::Symbolic:
        default: {
            auto has = [p](std::filesystem::perms bit) noexcept {
                return (p & bit) != std::filesystem::perms::none;
            };

            auto get_exec_char =
              [](bool has_exec, bool has_special, char upper_special) noexcept -> char {
                if (has_special) {
                    return has_exec ? static_cast<char>(upper_special + 32) : upper_special;
                }

                return has_exec ? 'x' : '-';
            };

            std::array<char, 9> str{
                // Owner
                has(perms::owner_read) ? 'r' : '-',
                has(perms::owner_write) ? 'w' : '-',
                get_exec_char(has(perms::owner_exec), has(perms::set_uid), 'S'),

                // Group
                has(perms::group_read) ? 'r' : '-',
                has(perms::group_write) ? 'w' : '-',
                get_exec_char(has(perms::group_exec), has(perms::set_gid), 'S'),

                // Others
                has(perms::others_read) ? 'r' : '-',
                has(perms::others_write) ? 'w' : '-',
                get_exec_char(has(perms::others_exec), has(perms::sticky_bit), 'T'),
            };

            return std::copy(str.cbegin(), str.cend(), ctx.out());
        }
        }
    }
};

template <>
struct fmt::formatter<std::filesystem::file_type> : fmt::formatter<std::string_view>
{
    auto format(std::filesystem::file_type type, fmt::format_context &ctx) const
    {
        std::string_view name = "unknown";
        switch (type) {
        case std::filesystem::file_type::none:
            name = "none";
            break;
        case std::filesystem::file_type::not_found:
            name = "not found";
            break;
        case std::filesystem::file_type::regular:
            name = "regular";
            break;
        case std::filesystem::file_type::directory:
            name = "directory";
            break;
        case std::filesystem::file_type::symlink:
            name = "symlink";
            break;
        case std::filesystem::file_type::block:
            name = "block";
            break;
        case std::filesystem::file_type::character:
            name = "character";
            break;
        case std::filesystem::file_type::fifo:
            name = "fifo";
            break;
        case std::filesystem::file_type::socket:
            name = "socket";
            break;
        case std::filesystem::file_type::unknown:
            name = "unknown";
            break;
        }

        return fmt::formatter<std::string_view>::format(name, ctx);
    }
};

template <>
struct fmt::formatter<linyaps_box::os::sys::open_option>
{
    constexpr auto parse(fmt::format_parse_context &ctx)
    {
        const auto *it = ctx.begin();
        const auto *end = ctx.end();
        if (UNLIKELY(it != end && *it != '}')) {
            throw fmt::format_error("invalid format specifier for open_how");
        }

        return it;
    }

    template <typename FormatContext>
    auto format(const linyaps_box::os::sys::open_option &opt, FormatContext &ctx) const
    {
        return fmt::format_to(ctx.out(),
                              "open_option{{ access_mode: {}, flags: {} }}",
                              opt.acc_mode(),
                              opt.flags());
    }
};

template <>
struct fmt::formatter<linyaps_box::os::sys::open_how>
{
    constexpr auto parse(fmt::format_parse_context &ctx)
    {
        const auto *it = ctx.begin();
        const auto *end = ctx.end();
        if (UNLIKELY(it != end && *it != '}')) {
            throw fmt::format_error("invalid format specifier for open_how");
        }

        return it;
    }

    template <typename FormatContext>
    auto format(const linyaps_box::os::sys::open_how &how, FormatContext &ctx) const
    {
        return fmt::format_to(ctx.out(),
                              "open_how{{ option {}, perms: {}, resolve: {} }}",
                              how.opt,
                              how.perms,
                              how.resolve);
    }
};
