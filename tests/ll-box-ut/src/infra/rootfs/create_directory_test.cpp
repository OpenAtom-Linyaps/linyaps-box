// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"
#include "gtest_compat.h"
#include "linyaps_box/infra/procfs/procfs.h"
#include "linyaps_box/infra/procfs/sysctl.h"
#include "linyaps_box/infra/rootfs.h"
#include "linyaps_box/os/fs.h"

#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace linyaps_box::test::rootfs {
namespace {

using namespace std::string_literals;

constexpr auto mkdirs_perm = std::filesystem::perms::owner_all | std::filesystem::perms::group_exec
  | std::filesystem::perms::others_exec;

constexpr auto invalidmode_perm = std::filesystem::perms::set_gid
  | std::filesystem::perms::owner_all | std::filesystem::perms::group_all
  | std::filesystem::perms::others_all;

struct CreateDirectoryCase
{
    const char *name;
    const char *path;
    std::filesystem::perms perm{ os::default_dir_perm };
    enum class Expect : uint8_t {
        success_dir,
        failure_error,
    } expect;

    const char *check_dir{ nullptr };
    std::error_code error{ };
    std::function<void(const TempDir &)> prepare{ }; // NOLINT
};
LINYAPS_BOX_NAMED_PRINTER(CreateDirectoryCase)

class VfsCreateDirectory : public ::testing::TestWithParam<CreateDirectoryCase>
{
};

TEST_P(VfsCreateDirectory, CreateDirectory)
{
    const auto &c = GetParam();
    SCOPED_TRACE(c.path);

    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    if (c.prepare) {
        c.prepare(d);
    }

    auto fd = root.create_directory(c.path, c.perm);
    switch (c.expect) {
    case CreateDirectoryCase::Expect::success_dir: {
        ASSERT_TRUE(fd) << c.path << ": " << fd.error().message();
        EXPECT_TRUE(std::filesystem::is_directory(d.path() / c.check_dir)) << c.check_dir;
    } break;
    case CreateDirectoryCase::Expect::failure_error: {
        ASSERT_FALSE(fd);
        EXPECT_EQ(fd.error(), c.error);
    } break;
    }
}

auto get_create_directory_testcases() noexcept -> const std::vector<CreateDirectoryCase> &
{
    const static std::vector<CreateDirectoryCase> create_directory_cases{
        {
          "CreateDirectory",
          "newdir",
          os::default_dir_perm,
          CreateDirectoryCase::Expect::success_dir,
          "newdir",
        },
        {
          "CreateDirectoryExisting",
          "a",
          os::default_dir_perm,
          CreateDirectoryCase::Expect::failure_error,
          nullptr,
          std::make_error_code(std::errc::file_exists),
          [](const TempDir &d) {
              std::filesystem::create_directories(d.path() / "a");
          },
        },
        {
          "CreateDirectoryNonExistentParent",
          "a/b/c",
          os::default_dir_perm,
          CreateDirectoryCase::Expect::failure_error,
          nullptr,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
    };

    return create_directory_cases;
}

INSTANTIATE_TEST_SUITE_P(CreateDirectoryCases,
                         VfsCreateDirectory,
                         ::testing::ValuesIn(get_create_directory_testcases()),
                         [](const ::testing::TestParamInfo<CreateDirectoryCase> &info) {
                             return std::string{ info.param.name };
                         });

TEST(VfsWriteContract, CreateDirectoryFollowsMkdirDirectorySemantics)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));

    const auto first = root.create_directory("first/");
    ASSERT_TRUE(first) << first.error().message();
    EXPECT_TRUE(std::filesystem::is_directory(d.path() / "first"));

    const auto second = root.create_directory("second//");
    ASSERT_TRUE(second) << second.error().message();
    EXPECT_TRUE(std::filesystem::is_directory(d.path() / "second"));

    const auto again = root.create_directory("first/");
    ASSERT_FALSE(again);
    EXPECT_EQ(again.error(), std::errc::file_exists);

    const auto empty = root.create_directory("");
    ASSERT_FALSE(empty);
    EXPECT_EQ(empty.error(), std::errc::no_such_file_or_directory);

    const auto root_path = root.create_directory("/");
    ASSERT_FALSE(root_path);
    EXPECT_EQ(root_path.error(), std::errc::file_exists);

    for (const auto *dot : { ".", ".." }) {
        SCOPED_TRACE(dot);
        const auto result = root.create_directory(dot);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error(), std::errc::invalid_argument);
    }

    write_file(d.path() / "file", "x");
    const auto under_file = root.create_directory("file/child");
    ASSERT_FALSE(under_file);
    EXPECT_EQ(under_file.error(), std::errc::not_a_directory);
}

TEST(VfsCreate, CreateDirectoryRejectsInvalidMode)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));

    for (const auto perm : { invalidmode_perm, std::filesystem::perms::unknown }) {
        const auto result = root.create_directory("bad", perm);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error(), std::errc::invalid_argument);
        EXPECT_FALSE(std::filesystem::exists(d.path() / "bad"));
    }

    constexpr auto sticky = std::filesystem::perms::all | std::filesystem::perms::sticky_bit;
    const auto result = root.create_directory("sticky", sticky);
    ASSERT_TRUE(result) << result.error().message();
    EXPECT_TRUE(std::filesystem::is_directory(d.path() / "sticky"));
}

struct CreateDirectoriesCase
{
    const char *name;
    std::vector<std::pair<const char *, const char *>> mkdirs;
    std::filesystem::perms perm = os::default_dir_perm;
    enum class Expect : uint8_t {
        success,
        failure,
        failure_error,
    } expect;
    std::error_code error{ };
};
LINYAPS_BOX_NAMED_PRINTER(CreateDirectoriesCase)

class VfsCreateDirectories : public ::testing::TestWithParam<CreateDirectoriesCase>
{
};

TEST_P(VfsCreateDirectories, MkdirAll)
{
    const auto tree = BasicTree{ };
    const auto root = tree.open();
    const auto &c = GetParam();

    for (const auto &[path, check_dir] : c.mkdirs) {
        SCOPED_TRACE(path);
        auto fd = root.create_directories(path, c.perm);
        switch (c.expect) {
        case CreateDirectoriesCase::Expect::success: {
            ASSERT_TRUE(fd) << path << ": " << fd.error().message();
            if (check_dir != nullptr) {
                EXPECT_TRUE(std::filesystem::is_directory(tree.base / check_dir)) << check_dir;
            }
        } break;
        case CreateDirectoriesCase::Expect::failure: {
            EXPECT_FALSE(fd) << path << " should be rejected";
        } break;
        case CreateDirectoriesCase::Expect::failure_error: {
            ASSERT_FALSE(fd);
            EXPECT_EQ(fd.error(), c.error);
        } break;
        }
    }
}

auto get_create_directories_testcases() noexcept -> const std::vector<CreateDirectoriesCase> &
{
    const static std::vector<CreateDirectoriesCase> create_directories_cases{
        {
          "MkdirAllSuccessFamily",
          {
            { "a", nullptr },
            { "a/b/c/d/e/f/g/h/i/j", "a/b/c/d/e/f/g/h/i/j" },
            { "x/y/z/", "x/y/z" },
            { "e/foo", "b/c/d/e/foo" },
            { "b/c/../c/./d/e/f/g/h", "b/c/d/e/f/g/h" },
            { "e/../dd/ee/ff", "b/c/d/dd/ee/ff" },
            { "link1/target_abs/foo", "target/foo" },
            { "link1/target_rel/foo", "target/foo" },
          },
          mkdirs_perm,
          CreateDirectoriesCase::Expect::success,
        },
        {
          "MkdirAllAfterLinkToRoot",
          { { "root-link1/new/sub", "new/sub" } },
          mkdirs_perm,
          CreateDirectoriesCase::Expect::success,
        },
        {
          "MkdirAllTrailingDot",
          { { "foobar/.", "foobar" } },
          os::default_dir_perm,
          CreateDirectoriesCase::Expect::success,
        },
        {
          "MkdirAllNonDirFamily",
          {
            { "b-file", nullptr },
            { "b/c/file/subdir", nullptr },
            { "a-fake1/foo", nullptr },
            { "loop/link", nullptr },
          },
          mkdirs_perm,
          CreateDirectoriesCase::Expect::failure_error,
          std::make_error_code(std::errc::not_a_directory),
        },
        {
          "MkdirAllTrailingDotdot",
          { { "foobar/..", nullptr } },
          os::default_dir_perm,
          CreateDirectoriesCase::Expect::failure,
        },
        {
          "MkdirAllDotdotInNonexisting",
          { { "a/b/c/d/e/f/g/h/i/j/k/../lmnop", nullptr } },
          mkdirs_perm,
          CreateDirectoriesCase::Expect::failure_error,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
    };

    return create_directories_cases;
}

INSTANTIATE_TEST_SUITE_P(CreateDirectoriesCases,
                         VfsCreateDirectories,
                         ::testing::ValuesIn(get_create_directories_testcases()),
                         [](const ::testing::TestParamInfo<CreateDirectoriesCase> &info) {
                             return std::string{ info.param.name };
                         });

TEST(VfsWriteContract, CreateDirectoriesRejectsNullBeforeCreatingPrefix)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    const auto path = std::filesystem::path{ "first" } / std::filesystem::path{ "second\0third"s };

    const auto result = root.create_directories(path);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), std::errc::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "first"));
}

TEST(VfsWriteContract, CreateDirectoriesRejectsDotdotInMissingSuffix)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));

    const auto result = root.create_directories("partial/../next");
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), std::errc::no_such_file_or_directory);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "partial"));
    EXPECT_FALSE(std::filesystem::exists(d.path() / "next"));
}

TEST(VfsCreate, MkdirAllRootPath)
{
    const auto tree = BasicTree{ };
    const auto root = tree.open();
    for (const auto *path : { "/", ".", ".." }) {
        SCOPED_TRACE(path);
        const auto fd = root.create_directories(path, os::default_dir_perm);
        ASSERT_TRUE(fd) << fd.error().message();
        EXPECT_TRUE(std::filesystem::equivalent(os::proc_path(fd->ref()), tree.base));
    }
}

TEST(VfsCreate, MkdirAllInvalidMode)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    const auto fd = root.create_directories("foo", invalidmode_perm);
    ASSERT_FALSE(fd);
    EXPECT_EQ(fd.error(), std::errc::invalid_argument);
}

TEST(VfsScoped, CreatesMissingSuffixAfterNestedSymlinks)
{
    TempDir d;
    std::filesystem::create_directories(d.path() / "real/sub");
    std::filesystem::create_symlink("real", d.path() / "b");
    std::filesystem::create_symlink("b", d.path() / "a");
    std::filesystem::create_symlink("a/sub", d.path() / "nested");
    const auto root = os::throw_if_error(open_root(d.path()));

    const auto chain = root.create_directories("a/new/child");
    ASSERT_TRUE(chain) << chain.error().message();
    EXPECT_TRUE(
      std::filesystem::equivalent(os::proc_path(chain->ref()), d.path() / "real/new/child"));

    const auto nested = root.create_directories("nested/dir/");
    ASSERT_TRUE(nested) << nested.error().message();
    EXPECT_TRUE(
      std::filesystem::equivalent(os::proc_path(nested->ref()), d.path() / "real/sub/dir"));
}

TEST(VfsScoped, DoesNotCreateMissingSymlinkTargets)
{
    TempDir d;
    std::filesystem::create_directory(d.path() / "real");
    std::filesystem::create_symlink("real/absent", d.path() / "broken");
    std::filesystem::create_symlink("broken/sub", d.path() / "outer");
    const auto root = os::throw_if_error(open_root(d.path()));

    const auto result = root.create_directories("outer/x/y");
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), std::errc::not_a_directory);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "real/absent"));
}

TEST(VfsScoped, ProtectsOnlyTrailingSymlinksInStickyDirectories)
{
    TempDir d;
    const auto sticky = d.path() / "sticky";
    std::filesystem::create_directories(sticky / "target");
    std::filesystem::create_symlink("target", sticky / "link");
    std::filesystem::create_symlink("link/", sticky / "outer");
    std::filesystem::create_symlink("link/.", sticky / "inner");
    if (::lchown((sticky / "link").c_str(), ::geteuid() == 0 ? 1 : 0, -1) != 0) {
        if (errno == EPERM || errno == EINVAL) {
            GTEST_SKIP() << "requires a second mapped UID and permission to change ownership";
        }
        FAIL() << os::make_error_code(errno);
    }
    ASSERT_EQ(::chmod(sticky.c_str(), 01777), 0);
    const auto root = os::throw_if_error(open_root(sticky));
    EXPECT_TRUE(root.create_directory("link/child"));
    EXPECT_TRUE(root.create_directories("outer/new/sub"));
    EXPECT_TRUE(root.create_directories("link/."));
    EXPECT_TRUE(root.create_directories("inner"));
    EXPECT_TRUE(std::filesystem::is_directory(sticky / "target/child"));
    EXPECT_TRUE(std::filesystem::is_directory(sticky / "target/new/sub"));

    unsigned enabled{ };
    if (std::ifstream("/proc/sys/fs/protected_symlinks") >> enabled && enabled == 0) {
        return;
    }
    for (const auto *path : { "link", "link/", "outer", "outer/" }) {
        try {
            const auto result = root.create_directories(path);
            ASSERT_FALSE(result) << path;
            EXPECT_EQ(result.error(), std::errc::permission_denied) << path;
        } catch (const std::system_error &e) {
            // Only userspace resolution needs to read through a separate /proc/sys mount.
            ASSERT_EQ(e.code(), std::errc::cross_device_link) << path;
            const auto proc = os::throw_if_error(infra::procfs::open());
            EXPECT_THROW(static_cast<void>(infra::sysctl{ proc }.protected_symlinks()),
                         std::system_error);
        }
    }
}

} // namespace
} // namespace linyaps_box::test::rootfs
