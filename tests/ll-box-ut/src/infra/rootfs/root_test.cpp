// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"
#include "gtest_compat.h"
#include "linyaps_box/infra/rootfs.h"
#include "linyaps_box/os/fs.h"

#include <filesystem>
#include <system_error>

namespace linyaps_box::test::rootfs {
namespace {

TEST(VfsRoot, RejectsSymlinkedRootfs)
{
    const TempDir d;
    const auto real = d.path() / "real";
    std::filesystem::create_directories(real);
    const auto link = d.path() / "rootlink";
    std::error_code ec;
    std::filesystem::create_symlink(real, link, ec);
    ASSERT_FALSE(ec) << ec.message();
    for (const auto &path : { link, std::filesystem::path{ link.native() + "/" } }) {
        SCOPED_TRACE(path);
        auto root = open_root(path);
        ASSERT_FALSE(root);
        EXPECT_EQ(root.error(), std::errc::not_a_directory);
    }
}

TEST(VfsRoot, OpenVariants)
{
    // "/" directly.
    {
        auto root = open_root("/");
        ASSERT_TRUE(root.has_value());
        EXPECT_TRUE(root->valid());
    }

    // Through a symlinked parent directory.
    {
        const TempDir d;
        const auto real = d.path() / "real";
        std::filesystem::create_directories(real / "rootfs");
        const auto link = d.path() / "link";
        std::error_code ec;
        std::filesystem::create_symlink("real", link, ec);
        ASSERT_FALSE(ec) << ec.message();

        auto root = open_root(link / "rootfs");
        ASSERT_TRUE(root.has_value());
        EXPECT_TRUE(root->valid());
    }

    // With a non-lexical ".." component.
    {
        const TempDir d;
        std::filesystem::create_directories(d.path() / "x" / "rootfs");
        auto root = open_root(d.path() / "x" / ".." / "x" / "rootfs");
        ASSERT_TRUE(root.has_value());
        EXPECT_TRUE(root->valid());
    }
}

TEST(VfsRoot, ReopenSucceeds)
{
    const TempDir d;
    auto root = open_root(d.path());
    ASSERT_TRUE(root);
    auto r = root->reopen_after_mount();
    ASSERT_TRUE(r) << r.error().message();
    EXPECT_TRUE(root->valid());
    EXPECT_EQ(os::current_path(root->ref()).string(), d.path().string());
}

} // namespace
} // namespace linyaps_box::test::rootfs
