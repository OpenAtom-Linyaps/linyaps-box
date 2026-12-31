// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "gtest_compat.h"
#include "linyaps_box/os/fs.h"
#include "support/temp_dir.h"

#include <array>
#include <filesystem>
#include <type_traits>
#include <utility>

#include <unistd.h>

namespace linyaps_box::test {
namespace {

constexpr auto mkdirs_perm = std::filesystem::perms::owner_all | std::filesystem::perms::group_exec
  | std::filesystem::perms::others_exec;

TEST(VfsDirFd, TakesOwnershipOfDirectory)
{
    static_assert(std::is_nothrow_constructible_v<os::dir_fd, os::file_descriptor>);
    static_assert(!std::is_convertible_v<os::file_descriptor, os::dir_fd>);

    TempDir d;
    auto fd = os::throw_if_error(os::open(
      d.path(),
      { os::sys::open_flag::cloexec | os::sys::open_flag::directory, os::sys::access_mode::path }));
    const auto original = fd.get();
    os::dir_fd dir{ std::move(fd) };
    EXPECT_FALSE(fd.valid());
    EXPECT_EQ(dir.get(), original);
    EXPECT_TRUE(os::mkdirat(dir, "child", mkdirs_perm));
    EXPECT_TRUE(std::filesystem::is_directory(d.path() / "child"));
}

TEST(VfsUnscoped, OpenReadsHost)
{
    const TempDir d;
    write_file(d.path() / "u.txt", "u");
    auto fd =
      os::open(d.path() / "u.txt",
               os::sys::open_option(os::sys::open_flag{ }, os::sys::access_mode::read_only));
    ASSERT_TRUE(fd.has_value());
    std::array<char, 2> buf{ };
    EXPECT_EQ(::read(fd->get(), buf.data(), 1), 1);
    EXPECT_EQ(buf[0], 'u');
}

} // namespace
} // namespace linyaps_box::test
