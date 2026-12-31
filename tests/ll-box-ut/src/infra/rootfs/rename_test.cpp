// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"
#include "gtest_compat.h"
#include "linyaps_box/infra/rootfs.h"
#include "linyaps_box/os/fs.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace linyaps_box::test::rootfs {
namespace {

struct RenameCase
{
    const char *name;
    std::vector<std::pair<const char *, const char *>> moves;
    os::sys::rename_flag flag{ os::sys::rename_flag::none };
    enum class Expect : uint8_t {
        success,
        failure,
        failure_error,
        exchange,
    } expect;
    const char *dst_exists{ nullptr };
    const char *src_gone{ nullptr };
    std::error_code error{ };
};
LINYAPS_BOX_NAMED_PRINTER(RenameCase)

class VfsRename : public ::testing::TestWithParam<RenameCase>
{
};

TEST_P(VfsRename, Rename)
{
    const auto tree = BasicTree{ };
    const auto root = tree.open();
    const auto &c = GetParam();

    for (const auto &[src, dst] : c.moves) {
        SCOPED_TRACE(std::string{ src } + " -> " + dst);
        auto r = root.rename(src, dst, c.flag);
        switch (c.expect) {
        case RenameCase::Expect::success: {
            ASSERT_TRUE(r) << src << " -> " << dst << ": " << r.error().message();
            if (c.dst_exists != nullptr) {
                EXPECT_TRUE(std::filesystem::exists(tree.base / c.dst_exists)) << c.dst_exists;
            }

            if (c.src_gone != nullptr) {
                EXPECT_FALSE(std::filesystem::exists(tree.base / c.src_gone)) << c.src_gone;
            }
        } break;
        case RenameCase::Expect::failure: {
            EXPECT_FALSE(r) << src << " -> " << dst << " should be rejected";
        } break;
        case RenameCase::Expect::failure_error: {
            ASSERT_FALSE(r) << src << " -> " << dst;
            EXPECT_EQ(r.error(), c.error) << src << " -> " << dst << ": " << r.error().message();
        } break;
        case RenameCase::Expect::exchange: {
            ASSERT_TRUE(r) << src << " <-> " << dst << ": " << r.error().message();
            EXPECT_TRUE(std::filesystem::is_symlink(tree.base / src)) << src;
            EXPECT_TRUE(std::filesystem::is_directory(tree.base / dst)) << dst;
        } break;
        }
    }
}

auto get_rename_testcases() noexcept -> const std::vector<RenameCase> &
{
    const static std::vector<RenameCase> rename_cases{
        {
          "Dir",
          { { "a", "aa" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::success,
          "aa",
          "a",
        },
        {
          "NonEmptyDir",
          { { "b", "bb" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::success,
          "bb",
          "b",
        },
        {
          "File",
          { { "b/c/file", "bb-file" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::success,
          "bb-file",
          "b/c/file",
        },
        {
          "Exchange",
          { { "a", "e" } },
          os::sys::rename_flag::exchange,
          RenameCase::Expect::exchange,
        },
        {
          "ExchangeNonExistent",
          { { "a", "aa" } },
          os::sys::rename_flag::exchange,
          RenameCase::Expect::failure_error,
          nullptr,
          nullptr,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
        {
          // The VFS looks up the source before checking the destination's type.
          "ExchangeMissingSourceBeforeTrailingSlashCheck",
          { { "missing", "b/c/file/" } },
          os::sys::rename_flag::exchange,
          RenameCase::Expect::failure_error,
          nullptr,
          nullptr,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
        {
          "FileTrailingSlashSrc",
          { { "b/c/file/", "aa" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::failure_error,
          nullptr,
          nullptr,
          std::make_error_code(std::errc::not_a_directory),
        },
        {
          "FileTrailingSlashDst",
          { { "b/c/file", "aa/" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::failure,
        },
        {
          "DirTrailingSlashDst",
          { { "a", "aa/" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::success,
          "aa",
          "a",
        },
        {
          "ParentdirTrailingSlash",
          { { "b/c//d", "aa" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::success,
          "aa",
          "b/c/d",
        },
        {
          "DirTrailingSlashSrc",
          { { "a/", "aa" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::success,
          "aa",
          "a",
        },
        {
          "Noreplace",
          { { "a", "aa" } },
          os::sys::rename_flag::noreplace,
          RenameCase::Expect::success,
          "aa",
          "a",
        },
        {
          "NoreplaceEexist",
          { { "a", "e" } },
          os::sys::rename_flag::noreplace,
          RenameCase::Expect::failure_error,
          nullptr,
          nullptr,
          std::make_error_code(std::errc::file_exists),
        },
        {
          "SymlinkTrailingSlashSrc",
          { { "e/", "new" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::failure_error,
          nullptr,
          nullptr,
          std::make_error_code(std::errc::not_a_directory),
        },
        {
          "SymlinkTrailingSlashDst",
          { { "e", "new/" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::failure_error,
          nullptr,
          nullptr,
          std::make_error_code(std::errc::not_a_directory),
        },
        {
          "SymlinkTrailingSlashDstExisting",
          { { "a", "e/" } },
          os::sys::rename_flag::none,
          RenameCase::Expect::failure_error,
          nullptr,
          nullptr,
          std::make_error_code(std::errc::not_a_directory),
        },
        {
          "ExchangeTrailingSlashFailures",
          { { "a/", "e/" }, { "a", "e/" } },
          os::sys::rename_flag::exchange,
          RenameCase::Expect::failure,
        },
        {
          "TrailingDotDotdotFailures",
          { { "a/.", "aa" }, { "a", "aa/." }, { "b/c/..", "aa" }, { "a", "aa/.." } },
          os::sys::rename_flag::none,
          RenameCase::Expect::failure_error,
          nullptr,
          nullptr,
          std::make_error_code(std::errc::invalid_argument),
        },
    };

    return rename_cases;
}

INSTANTIATE_TEST_SUITE_P(RenameCases,
                         VfsRename,
                         ::testing::ValuesIn(get_rename_testcases()),
                         [](const ::testing::TestParamInfo<RenameCase> &info) {
                             return std::string{ info.param.name };
                         });

TEST(VfsWriteContract, RenameTrailingSlashDestinationUsesLeafName)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));

    ASSERT_TRUE(root.create_directory("src"));
    const auto renamed = root.rename("src", "dst/");
    ASSERT_TRUE(renamed) << renamed.error().message();
    EXPECT_TRUE(std::filesystem::is_directory(d.path() / "dst"));
    EXPECT_FALSE(std::filesystem::exists(d.path() / "src"));

    write_file(d.path() / "file", "x");
    const auto file_rename = root.rename("file", "file2/");
    ASSERT_FALSE(file_rename);
    EXPECT_EQ(file_rename.error(), std::errc::not_a_directory);
    EXPECT_TRUE(std::filesystem::exists(d.path() / "file"));
    EXPECT_FALSE(std::filesystem::exists(d.path() / "file2"));
}

TEST(VfsRename, RenameRootPath)
{
    const auto tree = BasicTree{ };
    const auto root = tree.open();
    for (const auto *src : { "/", ".", ".." }) {
        auto r = root.rename(src, "aa");
        EXPECT_FALSE(r) << src << " -> aa should be rejected";
    }
    for (const auto *dst : { "/", ".", ".." }) {
        auto r = root.rename("a", dst);
        EXPECT_FALSE(r) << "a -> " << dst << " should be rejected";
    }
}

TEST(VfsRename, ExchangeRequiresOnlyTheSlashedOperandToBeADirectory)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    ASSERT_TRUE(root.create_directory("dir"));
    write_file(d.path() / "file", "x");

    const auto exchange = os::sys::rename_flag::exchange;
    ASSERT_TRUE(root.rename("file", "dir//", exchange));
    EXPECT_TRUE(std::filesystem::is_directory(d.path() / "file"));
    EXPECT_EQ(read_text(d.path() / "dir"), "x");

    const auto invalid = root.rename("dir/", "file", exchange);
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error(), std::errc::not_a_directory);
    EXPECT_TRUE(std::filesystem::is_directory(d.path() / "file"));
    EXPECT_EQ(read_text(d.path() / "dir"), "x");
}

TEST(VfsRename, ExchangeTrailingSlashAndDanglingSymlink)
{
    const TempDir d;
    std::filesystem::create_directories(d.path() / "a");
    std::filesystem::create_directories(d.path() / "b");
    const auto root = os::throw_if_error(open_root(d.path()));

    write_file(d.path() / "a/marker", "from a");
    write_file(d.path() / "b/marker", "from b");
    auto exchanged = root.rename("a", "b/", os::sys::rename_flag::exchange);
    ASSERT_TRUE(exchanged) << exchanged.error().message();
    EXPECT_EQ(read_text(d.path() / "a/marker"), "from b");
    EXPECT_EQ(read_text(d.path() / "b/marker"), "from a");

    write_file(d.path() / "file", "x");
    auto non_dir_dst = root.rename("a", "file/", os::sys::rename_flag::exchange);
    ASSERT_FALSE(non_dir_dst);
    EXPECT_EQ(non_dir_dst.error(), std::errc::not_a_directory);
    EXPECT_TRUE(std::filesystem::is_directory(d.path() / "a"));
    EXPECT_TRUE(std::filesystem::is_regular_file(d.path() / "file"));

    std::error_code ec;
    std::filesystem::create_symlink("missing", d.path() / "dangling", ec);
    ASSERT_FALSE(ec) << ec.message();
    auto dangling_exchanged = root.rename("dangling", "file", os::sys::rename_flag::exchange);
    ASSERT_TRUE(dangling_exchanged) << dangling_exchanged.error().message();
    EXPECT_TRUE(std::filesystem::is_regular_file(d.path() / "dangling"));
    EXPECT_TRUE(std::filesystem::is_symlink(d.path() / "file"));
}

} // namespace
} // namespace linyaps_box::test::rootfs
