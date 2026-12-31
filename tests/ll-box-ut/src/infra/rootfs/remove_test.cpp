// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"
#include "gtest_compat.h"
#include "linyaps_box/infra/rootfs.h"
#include "linyaps_box/os/fs.h"

#include <fmt/format.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

namespace linyaps_box::test::rootfs {
namespace {

struct RemoveCase
{
    const char *name;
    enum class Op : uint8_t {
        file,
        dir,
        all,
    } op;

    std::vector<const char *> paths;
    enum class Expect : uint8_t {
        success,
        failure,
        failure_error,
    } expect;
    std::error_code error{ };
};
LINYAPS_BOX_NAMED_PRINTER(RemoveCase)

class VfsRemove : public ::testing::TestWithParam<RemoveCase>
{
};

TEST_P(VfsRemove, Remove)
{
    const auto tree = BasicTree{ };
    auto root = tree.open();
    const auto &c = GetParam();

    for (const auto *path : c.paths) {
        SCOPED_TRACE(path);
        auto r = [&]() -> os::Result<void> {
            switch (c.op) {
            case RemoveCase::Op::file:
                return root.remove_file(path);
            case RemoveCase::Op::dir:
                return root.remove_directory(path);
            case RemoveCase::Op::all:
                return root.remove_all(path);
            }
            return { };
        }();

        switch (c.expect) {
        case RemoveCase::Expect::success: {
            ASSERT_TRUE(r) << path << ": " << r.error().message();
            EXPECT_EQ(std::filesystem::symlink_status(tree.base / path).type(),
                      std::filesystem::file_type::not_found);
        } break;
        case RemoveCase::Expect::failure: {
            EXPECT_FALSE(r) << path << " should be rejected";
        } break;
        case RemoveCase::Expect::failure_error: {
            ASSERT_FALSE(r) << path;
            EXPECT_EQ(r.error(), c.error) << path << ": " << r.error().message();
        } break;
        }
    }
}

auto get_remove_testcases() noexcept -> const std::vector<RemoveCase> &
{
    const static std::vector<RemoveCase> remove_cases{
        {
          "RemoveFiles",
          RemoveCase::Op::file,
          { "b-file", "b/c/file", "a-fake1" },
          RemoveCase::Expect::success,
        },
        {
          "RemoveFileParentdirTrailingSlash",
          RemoveCase::Op::file,
          { "b/c//file" },
          RemoveCase::Expect::success,
        },
        { "RemoveDir", RemoveCase::Op::dir, { "a" }, RemoveCase::Expect::success },
        { "RemoveDirTrailingSlash", RemoveCase::Op::dir, { "a/" }, RemoveCase::Expect::success },
        {
          "RemoveAlls",
          RemoveCase::Op::all,
          { "b", "deep-rmdir", "a-fake1", "non-exist" },
          RemoveCase::Expect::success,
        },
        {
          "RemoveFileOnDir",
          RemoveCase::Op::file,
          { "a" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::is_a_directory),
        },
        {
          "RemoveFileNonExistent",
          RemoveCase::Op::file,
          { "non-exist" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
        {
          "RemoveFileNoexistTrailingSlash",
          RemoveCase::Op::file,
          { "abc/" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
        {
          "RemoveFileDirTrailingSlash",
          RemoveCase::Op::file,
          { "a/" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::is_a_directory),
        },
        {
          "RemoveFileDot",
          RemoveCase::Op::file,
          { "." },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::is_a_directory),
        },
        {
          "RemoveDirDot",
          RemoveCase::Op::dir,
          { "." },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::invalid_argument),
        },
        {
          "RemoveFileDotdot",
          RemoveCase::Op::file,
          { ".." },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::is_a_directory),
        },
        {
          "RemoveDirDotdot",
          RemoveCase::Op::dir,
          { ".." },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::directory_not_empty),
        },
        {
          "RemoveFileTrailingDotFamily",
          RemoveCase::Op::file,
          { "b/c/file/.", "b/c/file/.." },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::not_a_directory),
        },
        {
          "RemoveDirNonEmpty",
          RemoveCase::Op::dir,
          { "b" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::directory_not_empty),
        },
        {
          "RemoveDirDanglingSymlink",
          RemoveCase::Op::dir,
          { "a-fake1" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::not_a_directory),
        },
        {
          "RemoveDirTrailingDot",
          RemoveCase::Op::dir,
          { "b/c/." },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::invalid_argument),
        },
        {
          "RemoveDirTrailingDotdot",
          RemoveCase::Op::dir,
          { "b/c/.." },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::directory_not_empty),
        },
        {
          "RemoveFileTrailingSlash",
          RemoveCase::Op::file,
          { "b/c/file/" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::not_a_directory),
        },
        { "RemoveDirOnFile", RemoveCase::Op::dir, { "b/c/file" }, RemoveCase::Expect::failure },
        {
          "RemoveFileEmpty",
          RemoveCase::Op::file,
          { "" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
        {
          "RemoveDirEmpty",
          RemoveCase::Op::dir,
          { "" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
        {
          "RemoveFileRoot",
          RemoveCase::Op::file,
          { "/" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::is_a_directory),
        },
        {
          "RemoveDirRoot",
          RemoveCase::Op::dir,
          { "/" },
          RemoveCase::Expect::failure_error,
          std::make_error_code(std::errc::invalid_argument),
        },
        {
          "RemoveAllRootPath",
          RemoveCase::Op::all,
          { "/", ".", ".." },
          RemoveCase::Expect::failure,
        },
    };

    return remove_cases;
}

INSTANTIATE_TEST_SUITE_P(RemoveCases,
                         VfsRemove,
                         ::testing::ValuesIn(get_remove_testcases()),
                         [](const ::testing::TestParamInfo<RemoveCase> &info) {
                             return std::string{ info.param.name };
                         });

TEST(VfsWriteContract, RemoveAllTrailingSlashRequiresDirectory)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    write_file(d.path() / "file", "keep");
    std::filesystem::create_directories(d.path() / "dir/sub");
    write_file(d.path() / "dir/sub/marker", "keep");
    std::filesystem::create_directory_symlink("dir", d.path() / "link");

    for (const auto *path : { "file/", "link//" }) {
        SCOPED_TRACE(path);
        const auto removed = root.remove_all(path);
        ASSERT_FALSE(removed);
        EXPECT_EQ(removed.error(), std::errc::not_a_directory);
    }
    EXPECT_EQ(read_text(d.path() / "file"), "keep");
    EXPECT_TRUE(std::filesystem::is_symlink(d.path() / "link"));
    EXPECT_EQ(read_text(d.path() / "dir/sub/marker"), "keep");

    ASSERT_TRUE(root.remove_all("link"));
    EXPECT_EQ(std::filesystem::symlink_status(d.path() / "link").type(),
              std::filesystem::file_type::not_found);
    EXPECT_EQ(read_text(d.path() / "dir/sub/marker"), "keep");
    ASSERT_TRUE(root.remove_all("dir//"));
    EXPECT_FALSE(std::filesystem::exists(d.path() / "dir"));
    EXPECT_TRUE(root.remove_all("dir/"));
}

TEST(VfsWriteContract, RemoveAllHandlesWideDirectories)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    ASSERT_TRUE(root.create_directory("wide"));
    for (int i = 0; i < 128; ++i) {
        write_file(d.path() / "wide" / fmt::format("entry-{}", i), "data");
    }
    ASSERT_TRUE(root.remove_all("wide"));
    EXPECT_FALSE(std::filesystem::exists(d.path() / "wide"));
}

TEST(VfsWriteContract, RemoveAllStopsBeforeDescendingOnPermissionDenied)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    const auto parent = d.path() / "parent";
    std::filesystem::create_directories(parent / "child");
    write_file(parent / "child/marker", "keep");

    constexpr auto read_only =
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec;
    std::filesystem::permissions(parent, read_only);
    if (::faccessat(AT_FDCWD, parent.c_str(), W_OK, AT_EACCESS) == 0) {
        std::filesystem::permissions(parent, std::filesystem::perms::owner_all);
        GTEST_SKIP() << "requires a caller without write permission on the parent";
    }
    const auto removed = root.remove_all("parent/child");
    std::filesystem::permissions(parent, std::filesystem::perms::owner_all);

    ASSERT_FALSE(removed);
    EXPECT_EQ(removed.error(), std::errc::permission_denied);
    EXPECT_EQ(read_text(parent / "child/marker"), "keep");
}

} // namespace
} // namespace linyaps_box::test::rootfs
