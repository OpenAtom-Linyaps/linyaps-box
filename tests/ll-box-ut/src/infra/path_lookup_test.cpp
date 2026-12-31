// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "gtest_compat.h"
#include "linyaps_box/infra/detail/path_lookup.h"
#include "linyaps_box/os/fs.h"
#include "support/temp_dir.h"

#include <filesystem>
#include <system_error>

namespace linyaps_box::test {
namespace {

TEST(VfsDirFd, PinDirectoryRejectsNonDirectories)
{
    using infra::detail::pin_component;

    TempDir d;
    write_file(d.path() / "regular", "test");
    std::filesystem::create_directory(d.path() / "dir");
    std::filesystem::create_directory_symlink("dir", d.path() / "link");
    const auto parent = os::throw_if_error(os::open(
      d.path(),
      { os::sys::open_flag::cloexec | os::sys::open_flag::directory, os::sys::access_mode::path }));
    EXPECT_TRUE(pin_component(parent, "dir", true));
    for (const auto *name : { "regular", "link" }) {
        EXPECT_TRUE(pin_component(parent, name));
        const auto result = pin_component(parent, name, true);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error(), std::errc::not_a_directory);
    }
}

} // namespace
} // namespace linyaps_box::test
