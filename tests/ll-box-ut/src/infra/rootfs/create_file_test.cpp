// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"
#include "gtest_compat.h"
#include "linyaps_box/infra/rootfs.h"
#include "linyaps_box/os/fs.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

#include <sys/stat.h>

namespace linyaps_box::test::rootfs {
namespace {

using namespace std::string_literals;

constexpr auto tmpfile_perm =
  std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;

struct CreateFileCase
{
    const char *name;
    std::vector<const char *> paths;
    utils::bitflags<os::sys::open_flag> flags{ os::sys::open_flag::none };
    std::filesystem::perms perm = os::default_new_file_perm;
    enum class Expect : uint8_t {
        success_exists,
        success_regular,
        failure,
        failure_error,
    } expect;
    std::error_code error{ };
    std::function<void(const TempDir &)> prepare{ }; // NOLINT
};
LINYAPS_BOX_NAMED_PRINTER(CreateFileCase)

class VfsCreateFile : public ::testing::TestWithParam<CreateFileCase>
{
};

TEST_P(VfsCreateFile, CreateFile)
{
    const auto &c = GetParam();

    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    if (c.prepare) {
        c.prepare(d);
    }

    for (const auto *path : c.paths) {
        SCOPED_TRACE(path);
        auto fd = root.create_file(path, c.flags, c.perm);
        switch (c.expect) {
        case CreateFileCase::Expect::success_exists: {
            ASSERT_TRUE(fd) << path << ": " << fd.error().message();
            EXPECT_TRUE(std::filesystem::exists(d.path() / path));

        } break;
        case CreateFileCase::Expect::success_regular: {
            if (!fd) {
                const auto err = fd.error();
                if (err == std::errc::operation_not_supported) {
                    GTEST_SKIP() << "Filesystem does not support O_TMPFILE: " << err.message();
                }

                FAIL() << "Failed to create tmpfile due to unexpected error: " << err.message();
            }

            auto st = os::fstat(fd->ref());
            ASSERT_TRUE(st);
            EXPECT_TRUE(S_ISREG(st->st_mode));
        } break;
        case CreateFileCase::Expect::failure: {
            EXPECT_FALSE(fd) << path << " should be rejected";
        } break;
        case CreateFileCase::Expect::failure_error: {
            ASSERT_FALSE(fd) << path;
            EXPECT_EQ(fd.error(), c.error) << path << ": " << fd.error().message();
        } break;
        }
    }
}

auto get_create_file_testcases() noexcept // NOLINT(readability-function-cognitive-complexity)
  -> const std::vector<CreateFileCase> &
{
    const static std::vector<CreateFileCase> create_file_cases{
        {
          "CreateFileSuccess",
          { "newfile", "b/c//foobar" },
          { },
          os::default_new_file_perm,
          CreateFileCase::Expect::success_exists,
          { },
          [](const TempDir &d) {
              std::filesystem::create_directories(d.path() / "b" / "c");
          },
        },
        {
          "CreateFileTrailingSlash",
          { "foobar/" },
          { },
          os::default_new_file_perm,
          CreateFileCase::Expect::failure,
        },
        {
          "CreateFileTrailingDot",
          { "foobar/." },
          { },
          os::default_new_file_perm,
          CreateFileCase::Expect::failure_error,
          std::make_error_code(std::errc::invalid_argument),
        },
        {
          "CreateFileOnDir",
          { "mydir" },
          { },
          os::default_new_file_perm,
          CreateFileCase::Expect::failure_error,
          std::make_error_code(std::errc::is_a_directory),
          [](const TempDir &d) {
              std::filesystem::create_directories(d.path() / "mydir");
          },
        },
        {
          "CreateFileOnSymlink",
          { "mylink" },
          { },
          os::default_new_file_perm,
          CreateFileCase::Expect::failure,
          { },
          [](const TempDir &d) {
              std::filesystem::create_symlink("target", d.path() / "mylink");
          },
        },
        {
          "CreateFileOexclOnSymlink",
          { "mylink" },
          os::sys::open_flag::exclusive,
          os::default_new_file_perm,
          CreateFileCase::Expect::failure_error,
          std::make_error_code(std::errc::file_exists),
          [](const TempDir &d) {
              std::filesystem::create_symlink("target", d.path() / "mylink");
          },
        },
        {
          "CreateFileRootPath",
          { "/", ".", ".." },
          { },
          os::default_new_file_perm,
          CreateFileCase::Expect::failure,
        },
        {
          "CreateFileTmpfileNoent",
          { "dir/newfile" },
          os::sys::open_flag::tmpfile | os::sys::open_flag::cloexec | os::sys::open_flag::exclusive,
          tmpfile_perm,
          CreateFileCase::Expect::failure_error,
          std::make_error_code(std::errc::no_such_file_or_directory),
          [](const TempDir &d) {
              std::filesystem::create_directories(d.path() / "dir");
          },
        },
        {
          "CreateFileTmpfileOnFile",
          { "afile" },
          os::sys::open_flag::tmpfile | os::sys::open_flag::cloexec | os::sys::open_flag::exclusive,
          tmpfile_perm,
          CreateFileCase::Expect::failure_error,
          std::make_error_code(std::errc::not_a_directory),
          [](const TempDir &d) {
              write_file(d.path() / "afile", "x");
          },
        },
        {
          "CreateFileTmpfile",
          { "tmpdir" },
          os::sys::open_flag::tmpfile | os::sys::open_flag::cloexec | os::sys::open_flag::exclusive,
          tmpfile_perm,
          CreateFileCase::Expect::success_regular,
          { },
          [](const TempDir &d) {
              std::filesystem::create_directories(d.path() / "tmpdir");
          },
        },
    };

    return create_file_cases;
}

INSTANTIATE_TEST_SUITE_P(CreateFileCases,
                         VfsCreateFile,
                         ::testing::ValuesIn(get_create_file_testcases()),
                         [](const ::testing::TestParamInfo<CreateFileCase> &info) {
                             return std::string{ info.param.name };
                         });

TEST(VfsScoped, DirectoryFlagAloneDoesNotRequestTmpfile)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    const auto file = root.create_file("missing", os::sys::open_flag::directory);
    ASSERT_FALSE(file);
    EXPECT_EQ(file.error(), std::errc::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "missing"));
}

TEST(VfsWriteContract, CreateFileRejectsEmbeddedNull)
{
    TempDir d;
    write_file(d.path() / "a", "keep");
    const auto root = os::throw_if_error(open_root(d.path()));

    const auto existing = root.create_file(std::filesystem::path{ "a\0b"s });
    ASSERT_FALSE(existing);
    EXPECT_EQ(existing.error(), std::errc::invalid_argument);
    EXPECT_EQ(read_text(d.path() / "a"), "keep");

    const auto missing = root.create_file(std::filesystem::path{ "c\0d"s });
    ASSERT_FALSE(missing);
    EXPECT_EQ(missing.error(), std::errc::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "c"));
}

TEST(VfsWriteContract, CreateFileAlwaysSetsCloseOnExec)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));

    const auto named = os::throw_if_error(root.create_file("file"));
    EXPECT_EQ(os::throw_if_error(os::fcntl_getfd(named.ref())), os::sys::fd_flag::cloexec);

    // Without O_EXCL an existing file keeps the old open behavior.
    const auto reopened = os::throw_if_error(root.create_file("file"));
    EXPECT_EQ(os::throw_if_error(os::fcntl_getfd(reopened.ref())), os::sys::fd_flag::cloexec);

    const auto exclusive = root.create_file("file", os::sys::open_flag::exclusive);
    ASSERT_FALSE(exclusive);
    EXPECT_EQ(exclusive.error(), std::errc::file_exists);
}

TEST(VfsWriteContract, CreateTmpfileAlwaysSetsCloseOnExec)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    const auto dir = root.create_directory("tmpdir");
    ASSERT_TRUE(dir) << dir.error().message();

    const auto tmpfile =
      root.create_file("tmpdir",
                       os::sys::open_flag::tmpfile | os::sys::open_flag::exclusive,
                       tmpfile_perm);
    if (!tmpfile && tmpfile.error() == std::errc::operation_not_supported) {
        GTEST_SKIP() << "Filesystem does not support O_TMPFILE";
    }
    ASSERT_TRUE(tmpfile) << tmpfile.error().message();
    EXPECT_EQ(os::throw_if_error(os::fcntl_getfd(tmpfile->ref())), os::sys::fd_flag::cloexec);
}

TEST(VfsWriteContract, CreateFileTmpfileFollowsDirectorySemantics)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    ASSERT_TRUE(root.create_directory("dir"));

    const auto empty = root.create_file("", os::sys::open_flag::tmpfile, tmpfile_perm);
    ASSERT_FALSE(empty);
    EXPECT_EQ(empty.error(), std::errc::no_such_file_or_directory);

    for (const auto *path : { ".", "/", "dir", "dir/", "dir/." }) {
        SCOPED_TRACE(path);
        const auto file =
          root.create_file(path,
                           os::sys::open_flag::tmpfile | os::sys::open_flag::exclusive,
                           tmpfile_perm);
        if (!file && file.error() == std::errc::operation_not_supported) {
            GTEST_SKIP() << "Filesystem does not support O_TMPFILE";
        }
        ASSERT_TRUE(file) << path << ": " << file.error().message();
        EXPECT_EQ(os::to_fs_file_type(os::throw_if_error(os::fstat(file->ref())).st_mode),
                  std::filesystem::file_type::regular);
        EXPECT_EQ(os::throw_if_error(os::fcntl_getfd(file->ref())), os::sys::fd_flag::cloexec);
    }
}

} // namespace
} // namespace linyaps_box::test::rootfs
