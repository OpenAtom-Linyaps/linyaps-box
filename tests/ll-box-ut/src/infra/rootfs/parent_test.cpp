// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"
#include "gtest_compat.h"
#include "linyaps_box/infra/rootfs.h"
#include "linyaps_box/os/fs.h"

#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

namespace linyaps_box::test::rootfs {
namespace {

using namespace std::string_literals;

// Returns the operation's error message, or an empty string on success. Used by
// the parameterized operation tables where only the outcome matters.
template <typename T>
auto result_message(const os::Result<T> &r) -> std::string
{
    return r.has_value() ? std::string{ } : r.error().message();
}

struct SymlinkedDirCase
{
    const char *name;
    std::function<void(const TempDir &)> prepare;
    std::function<std::string(infra::rootfs &)> op;
    std::function<void(const TempDir &)> check;
};
LINYAPS_BOX_NAMED_PRINTER(SymlinkedDirCase)

class VfsScopedThroughSymlinkedDir : public ::testing::TestWithParam<SymlinkedDirCase>
{
};

TEST_P(VfsScopedThroughSymlinkedDir, ThroughSymlinkedDir)
{
    const auto &c = GetParam();

    const TempDir d;
    std::filesystem::create_directories(d.path() / "real");
    std::error_code ec;
    std::filesystem::create_symlink("real", d.path() / "bin", ec);
    ASSERT_FALSE(ec) << ec.message();

    auto root = open_root(d.path());
    ASSERT_TRUE(root) << root.error().message();

    if (c.prepare) {
        c.prepare(d);
    }

    ASSERT_EQ(c.op(*root), "") << "operation through symlinked dir failed";
    c.check(d);
}

auto get_symlinked_dir_testcases() noexcept // NOLINT(readability-function-cognitive-complexity)
  -> const std::vector<SymlinkedDirCase> &
{
    const static std::vector<SymlinkedDirCase> symlinked_dir_cases{
        {
          "MkdirAllThroughSymlinkedDir",
          nullptr,
          [](infra::rootfs &root) {
              return result_message(root.create_directories("bin/foo", os::default_dir_perm));
          },
          [](const TempDir &d) {
              EXPECT_TRUE(std::filesystem::is_directory(d.path() / "real" / "foo"));
          },
        },
        {
          "CreateFileThroughSymlinkedDir",
          nullptr,
          [](infra::rootfs &root) {
              return result_message(root.create_file("bin/newfile",
                                                     os::sys::open_flag::none,
                                                     os::default_new_file_perm));
          },
          [](const TempDir &d) {
              EXPECT_TRUE(std::filesystem::is_regular_file(d.path() / "real" / "newfile"));
          },
        },
        {
          "CreateDirectoryThroughSymlinkedDir",
          nullptr,
          [](infra::rootfs &root) {
              return result_message(root.create_directory("bin/newdir", os::default_dir_perm));
          },
          [](const TempDir &d) {
              EXPECT_TRUE(std::filesystem::is_directory(d.path() / "real" / "newdir"));
          },
        },
        {
          "CreateSymlinkThroughSymlinkedDir",
          nullptr,
          [](infra::rootfs &root) {
              return result_message(root.create("bin/mylink", infra::symlink_spec{ "/target" }));
          },
          [](const TempDir &d) {
              EXPECT_TRUE(std::filesystem::is_symlink(d.path() / "real" / "mylink"));
          },
        },
        {
          "RemoveFileThroughSymlinkedDir",
          [](const TempDir &d) {
              write_file(d.path() / "real" / "target", "data");
          },
          [](infra::rootfs &root) {
              return result_message(root.remove_file("bin/target"));
          },
          [](const TempDir &d) {
              EXPECT_FALSE(std::filesystem::exists(d.path() / "real" / "target"));
          },
        },
        {
          "RemoveDirThroughSymlinkedDir",
          [](const TempDir &d) {
              std::filesystem::create_directories(d.path() / "real" / "subdir");
          },
          [](infra::rootfs &root) {
              return result_message(root.remove_directory("bin/subdir"));
          },
          [](const TempDir &d) {
              EXPECT_FALSE(std::filesystem::exists(d.path() / "real" / "subdir"));
          },
        },
        {
          "RemoveAllThroughSymlinkedDir",
          [](const TempDir &d) {
              const auto dir = d.path() / "real" / "target";
              std::filesystem::create_directories(dir);
              write_file(dir / "file", "data");
          },
          [](infra::rootfs &root) {
              return result_message(root.remove_all("bin/target"));
          },
          [](const TempDir &d) {
              EXPECT_FALSE(std::filesystem::exists(d.path() / "real" / "target"));
          },
        },
        {
          "RenameThroughSymlinkedDir",
          [](const TempDir &d) {
              write_file(d.path() / "real" / "src", "data");
          },
          [](infra::rootfs &root) {
              return result_message(root.rename("bin/src", "bin/dst"));
          },
          [](const TempDir &d) {
              EXPECT_TRUE(std::filesystem::exists(d.path() / "real" / "dst"));
              EXPECT_FALSE(std::filesystem::exists(d.path() / "real" / "src"));
          },
        },
    };

    return symlinked_dir_cases;
}

INSTANTIATE_TEST_SUITE_P(ScopedThroughSymlinkedDir,
                         VfsScopedThroughSymlinkedDir,
                         ::testing::ValuesIn(get_symlinked_dir_testcases()),
                         [](const ::testing::TestParamInfo<SymlinkedDirCase> &info) {
                             return std::string{ info.param.name };
                         });

TEST(VfsWriteContract, RejectsEmbeddedNullInParentDirectory)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    ASSERT_TRUE(root.create_directory("parent"));
    write_file(d.path() / "parent/marker", "keep");

    const std::filesystem::path bad_parent{ "parent\0suffix"s };
    const auto created = root.create_directory(bad_parent / "child");
    ASSERT_FALSE(created);
    EXPECT_EQ(created.error(), std::errc::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "parent/child"));

    const auto removed = root.remove_file(bad_parent / "marker");
    ASSERT_FALSE(removed);
    EXPECT_EQ(removed.error(), std::errc::invalid_argument);
    EXPECT_EQ(read_text(d.path() / "parent/marker"), "keep");
}

TEST(VfsWriteContract, RenameAndRemoveRejectEmbeddedNullBeforeMutating)
{
    TempDir d;
    write_file(d.path() / "a", "keep");
    const auto root = os::throw_if_error(open_root(d.path()));
    const auto bad = std::filesystem::path{ "a\0b"s };

    const auto renamed = root.rename(bad, "moved");
    ASSERT_FALSE(renamed);
    EXPECT_EQ(renamed.error(), std::errc::invalid_argument);
    EXPECT_TRUE(std::filesystem::exists(d.path() / "a"));
    EXPECT_FALSE(std::filesystem::exists(d.path() / "moved"));

    const auto renamed_dst = root.rename("a", bad);
    ASSERT_FALSE(renamed_dst);
    EXPECT_EQ(renamed_dst.error(), std::errc::invalid_argument);
    EXPECT_TRUE(std::filesystem::exists(d.path() / "a"));

    const auto removed = root.remove_file(bad);
    ASSERT_FALSE(removed);
    EXPECT_EQ(removed.error(), std::errc::invalid_argument);
    EXPECT_TRUE(std::filesystem::exists(d.path() / "a"));

    const auto removed_all = root.remove_all(bad);
    ASSERT_FALSE(removed_all);
    EXPECT_EQ(removed_all.error(), std::errc::invalid_argument);
    EXPECT_TRUE(std::filesystem::exists(d.path() / "a"));
}

TEST(VfsWriteContract, RejectsSpecialFinalSegmentsBeforeMutation)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    ASSERT_TRUE(root.create_directory("dir"));
    write_file(d.path() / "dir" / "marker", "keep");

    for (const auto *path : { "dir/./", "dir/../" }) {
        SCOPED_TRACE(path);
        const auto removed = root.remove_all(path);
        ASSERT_FALSE(removed);
        EXPECT_EQ(removed.error(), std::errc::invalid_argument);
        EXPECT_EQ(read_text(d.path() / "dir" / "marker"), "keep");
    }

    const auto removed_dir = root.remove_directory("dir/./");
    ASSERT_FALSE(removed_dir);
    EXPECT_EQ(removed_dir.error(), std::errc::invalid_argument);
    EXPECT_EQ(read_text(d.path() / "dir" / "marker"), "keep");

    const auto renamed_src = root.rename("dir/./", "renamed");
    ASSERT_FALSE(renamed_src);
    EXPECT_EQ(renamed_src.error(), std::errc::invalid_argument);
    EXPECT_TRUE(std::filesystem::exists(d.path() / "dir" / "marker"));
    EXPECT_FALSE(std::filesystem::exists(d.path() / "renamed"));

    const auto renamed_dst = root.rename("dir", "renamed/./");
    ASSERT_FALSE(renamed_dst);
    EXPECT_EQ(renamed_dst.error(), std::errc::invalid_argument);
    EXPECT_TRUE(std::filesystem::exists(d.path() / "dir" / "marker"));
    EXPECT_FALSE(std::filesystem::exists(d.path() / "renamed"));
}

} // namespace
} // namespace linyaps_box::test::rootfs
