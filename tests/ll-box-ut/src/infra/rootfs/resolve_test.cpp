// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"
#include "gtest_compat.h"
#include "linyaps_box/infra/rootfs.h"
#include "linyaps_box/io/stream.h"
#include "linyaps_box/os/fs.h"

#include <fmt/format.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <sys/stat.h>

namespace linyaps_box::test::rootfs {
namespace {

struct ResolveCase
{
    const char *name;
    std::vector<const char *> paths;
    enum class Expect : uint8_t {
        directory,
        regular,
        symlink,
        content,
        failure,
        failure_error,
    } expect;

    utils::bitflags<os::sys::open_flag> flags{ os::sys::open_flag::none };
    os::sys::access_mode mode{ os::sys::access_mode::path };
    const char *content{ nullptr };
    std::error_code error{ };
};
LINYAPS_BOX_NAMED_PRINTER(ResolveCase)

class VfsResolve : public ::testing::TestWithParam<ResolveCase>
{
};

TEST_P(VfsResolve, Resolve)
{
    const auto tree = BasicTree{ };
    tree.create_dangling_links();
    std::filesystem::create_directory_symlink(".", tree.base / "c");
    std::filesystem::create_directory(tree.base / "dangling-tricky");
    std::filesystem::create_symlink("../dangling/g/..", tree.base / "dangling-tricky/deep1");
    std::filesystem::create_symlink("/dangling/b/../../a", tree.base / "dangling-tricky/deep2");
    const auto root = tree.open();
    const auto &c = GetParam();

    for (const auto *path : c.paths) {
        SCOPED_TRACE(path);
        auto fd = root.open(path, os::sys::open_option{ c.flags, c.mode });
        switch (c.expect) {
        case ResolveCase::Expect::directory: {
            ASSERT_TRUE(fd) << path << ": " << fd.error().message();
            auto st = os::fstat(fd->ref());
            ASSERT_TRUE(st);
            EXPECT_TRUE(S_ISDIR(st->st_mode)) << path;
        } break;
        case ResolveCase::Expect::regular: {
            ASSERT_TRUE(fd) << path << ": " << fd.error().message();
            auto st = os::fstat(fd->ref());
            ASSERT_TRUE(st);
            EXPECT_TRUE(S_ISREG(st->st_mode)) << path;
        } break;
        case ResolveCase::Expect::symlink: {
            ASSERT_TRUE(fd) << path << ": " << fd.error().message();
            auto st = os::fstat(fd->ref());
            ASSERT_TRUE(st);
            EXPECT_TRUE(S_ISLNK(st->st_mode)) << path;
        } break;
        case ResolveCase::Expect::content: {
            ASSERT_TRUE(fd) << path << ": " << fd.error().message();
            EXPECT_EQ(os::throw_if_error(io::read_all(fd->ref())), c.content);
        } break;
        case ResolveCase::Expect::failure: {
            EXPECT_FALSE(fd) << path << " should be rejected";
        } break;
        case ResolveCase::Expect::failure_error: {
            ASSERT_FALSE(fd) << path;
            EXPECT_EQ(fd.error(), c.error) << path << ": " << fd.error().message();
        } break;
        }
    }
}

auto get_resolve_testcases() noexcept -> const std::vector<ResolveCase> &
{
    const static std::vector<ResolveCase> resolve_cases{
        {
          "DirectoryPaths",
          {
            "/",
            "/../../../../..",
            "a",
            "b/c",
            "b/c/d/e/f",
            "b///././c////.//d/./././///e////.//./f//././././",
            "root-link1",
            "root-link2",
            "e",
            "link1/target_abs",
            "link1/target_rel",
            "link2/link1_abs/target_abs",
            "link2/link1_abs/target_rel",
            "link2/link1_rel/target_abs",
            "link2/link1_rel/target_rel",
            "link3/target_abs",
            "link3/target_rel",
          },
          ResolveCase::Expect::directory,
        },
        { "CompleteFile", { "b/c/file" }, ResolveCase::Expect::regular },
        {
          "ParentAfterAbsoluteSymlink",
          { "//link2/link1_abs/target_abs/../b/c/file", "e/../../.././c/file" },
          ResolveCase::Expect::content,
          os::sys::open_flag::none,
          os::sys::access_mode::read_only,
          "file content",
        },
        {
          "SymlinkRelative",
          { "b-file" },
          ResolveCase::Expect::content,
          os::sys::open_flag::none,
          os::sys::access_mode::read_only,
          "file content",
        },
        {
          "NofollowSymlink",
          { "b-file" },
          ResolveCase::Expect::symlink,
          os::sys::open_flag::no_follow,
        },
        {
          "NofollowSymlinkDirectory",
          { "b-file" },
          ResolveCase::Expect::failure_error,
          os::sys::open_flag::no_follow | os::sys::open_flag::directory,
          os::sys::access_mode::path,
          nullptr,
          std::make_error_code(std::errc::not_a_directory),
        },
        {
          "NofollowSymlinkRead",
          { "b-file" },
          ResolveCase::Expect::failure_error,
          os::sys::open_flag::no_follow,
          os::sys::access_mode::read_only,
          nullptr,
          std::make_error_code(std::errc::too_many_symbolic_link_levels),
        },
        { "NonExistent", { "a/b/c/d/e/f/g/h" }, ResolveCase::Expect::failure },
        { "ComponentThroughFile", { "b/c/file/../foo" }, ResolveCase::Expect::failure },
        { "TrailingSlashFailures", { "b/c/file/", "b-file/" }, ResolveCase::Expect::failure },
        {
          "SymlinkLoop",
          { "loop/basic-loop1", "loop/basic-loop2", "loop/basic-loop3" },
          ResolveCase::Expect::failure_error,
          os::sys::open_flag::none,
          os::sys::access_mode::path,
          nullptr,
          std::make_error_code(std::errc::too_many_symbolic_link_levels),
        },
        {
          "DanglingSymlinks",
          {
            "a-fake1",
            "a-fake2",
            "a-fake3",
            "loop/link",
            "loop/link/../../../b/c/file",
            "dangling-tricky/deep1",
            "dangling-tricky/deep2",
            "dangling/a",
            "dangling/b/c",
            "dangling/c",
            "dangling/d/e",
            "dangling/e",
            "dangling/g",
            "c/a-fake1",
            "c/a-fake2",
            "c/a-fake3",
          },
          ResolveCase::Expect::failure_error,
          os::sys::open_flag::none,
          os::sys::access_mode::path,
          nullptr,
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
        {
          "NonLexicalPaths",
          {
            "link1/target_abs/foo",
            "link1/target_rel/foo",
            "link2/link1_abs/target_abs/foo",
            "link2/link1_abs/target_rel/foo",
            "link2/link1_rel/target_abs/foo",
            "link2/link1_rel/target_rel/foo",
            "link3/target_abs/foo",
            "link3/target_rel/foo",
          },
          ResolveCase::Expect::failure,
        },
    };

    return resolve_cases;
}

INSTANTIATE_TEST_SUITE_P(ResolveCases,
                         VfsResolve,
                         ::testing::ValuesIn(get_resolve_testcases()),
                         [](const ::testing::TestParamInfo<ResolveCase> &info) {
                             return std::string{ info.param.name };
                         });

TEST(VfsScoped, EmptyPathDoesNotOpenRoot)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    constexpr os::sys::open_option lookup{ os::sys::open_flag::none, os::sys::access_mode::path };
    const auto empty = root.open("", lookup);
    ASSERT_FALSE(empty);
    EXPECT_EQ(empty.error(), std::errc::no_such_file_or_directory);
    EXPECT_TRUE(root.open("/", lookup));
    EXPECT_TRUE(root.open(".", lookup));
}

TEST(VfsScoped, RejectsEmbeddedNullBeforeOpeningPrefix)
{
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    const std::filesystem::path name{ std::string{ 'a', '\0', 'b' } };
    std::filesystem::create_directory(d.path() / "a");

    const auto base = open_root(d.path() / name);
    ASSERT_FALSE(base);
    EXPECT_EQ(base.error(), std::errc::invalid_argument);
    const auto entry = root.open_directory(name);
    ASSERT_FALSE(entry);
    EXPECT_EQ(entry.error(), std::errc::invalid_argument);
}

TEST(VfsScoped, RejectsInvalidOpenOptions)
{
    using os::sys::access_mode;
    using os::sys::open_flag;
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    const auto reject = [&](os::sys::open_option opt) {
        const auto fd = root.open("missing", opt);
        ASSERT_FALSE(fd);
        EXPECT_EQ(fd.error(), std::errc::invalid_argument);
    };
    reject({ open_flag::create, access_mode::write_only });
    reject({ open_flag::exclusive, access_mode::read_only });
    reject({ open_flag::tmpfile, access_mode::read_write });
    reject({ open_flag::tmpfile, access_mode::path });
    reject({ open_flag::non_block, access_mode::path });
    reject({ open_flag::truncate, access_mode::path });
    reject({ open_flag::no_ctty, access_mode::path });
    EXPECT_FALSE(std::filesystem::exists(d.path() / "missing"));
}

TEST(VfsScoped, OpenAlwaysSetsCloseOnExec)
{
    using os::sys::access_mode;
    TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    write_file(d.path() / "file", "data");
    for (const auto mode : { access_mode::path,
                             access_mode::read_only,
                             access_mode::write_only,
                             access_mode::read_write }) {
        const auto fd = os::throw_if_error(root.open("file", { os::sys::open_flag::none, mode }));
        EXPECT_EQ(os::throw_if_error(os::fcntl_getfd(fd.ref())), os::sys::fd_flag::cloexec);
    }
}

TEST(VfsScoped, DotdotClampedAtRoot)
{
    const TempDir d;
    const auto base = d.path() / "root";
    std::filesystem::create_directory(base);
    write_file(base / "marker", "inside");
    write_file(d.path() / "marker", "outside");
    const auto root = os::throw_if_error(open_root(base));

    const auto fd =
      root.open("../marker", { os::sys::open_flag::none, os::sys::access_mode::path });

    ASSERT_TRUE(fd) << fd.error().message();
    EXPECT_TRUE(std::filesystem::equivalent(os::proc_path(fd->ref()), base / "marker"));
}

TEST(VfsScoped, SymlinkEscapeRejected)
{
    const TempDir d;
    const auto base = d.path() / "root";
    std::filesystem::create_directory(base);
    const auto outside = std::filesystem::absolute(d.path() / "outside");
    write_file(outside, "outside");
    std::filesystem::create_symlink(outside, base / "escape");
    const auto root = os::throw_if_error(open_root(base));

    const auto fd = root.open("escape", { os::sys::open_flag::none, os::sys::access_mode::path });

    ASSERT_FALSE(fd);
    EXPECT_EQ(fd.error(), std::errc::no_such_file_or_directory);
}

TEST(VfsScoped, ResolvedPathsNeverEscapeRoot)
{
    const BasicTree tree;
    std::filesystem::create_directory(tree.base / "etc");
    const auto marker = tree.base / "etc/passwd";
    write_file(marker, "inside");
    const auto root = tree.open();

    for (const auto *path : {
           "../etc/passwd",
           "../../etc/passwd",
           "/etc/passwd",
           "//etc/passwd",
           "a/../../etc/passwd",
           "b/c/../../../../../../etc/passwd",
           "root-link1/etc/passwd",
           "root-link2/etc/passwd",
           "e/../../../../etc/passwd",
           "link1/target_rel/../../../etc/passwd",
         }) {
        SCOPED_TRACE(path);
        const auto fd = root.open(path, { os::sys::open_flag::none, os::sys::access_mode::path });
        ASSERT_TRUE(fd) << fd.error().message();
        EXPECT_TRUE(std::filesystem::equivalent(os::proc_path(fd->ref()), marker));
    }
}

TEST(VfsScoped, RelativeSymlinkResolves)
{
    const TempDir d;
    std::filesystem::create_directories(d.path() / "a");
    write_file(d.path() / "a" / "real.txt", "inside");
    std::error_code ec;
    std::filesystem::create_symlink("real.txt", d.path() / "a" / "link", ec);
    ASSERT_FALSE(ec) << ec.message();
    auto root = open_root(d.path());
    ASSERT_TRUE(root) << root.error().message();
    auto fd = root->open("a/link", { os::sys::open_flag{ }, os::sys::access_mode::read_only });
    ASSERT_TRUE(fd.has_value());
    EXPECT_EQ(os::throw_if_error(io::read_all(fd->ref())), "inside");
}

TEST(VfsScoped, VeryLongSymlinkChainIsRejectedConsistently)
{
    const TempDir d;
    std::filesystem::create_directories(d.path() / "real");
    write_file(d.path() / "real" / "file", "inside");
    constexpr int chain_length = 200;
    for (int i = 0; i < chain_length; ++i) {
        const auto target =
          i == chain_length - 1 ? std::string{ "real" } : fmt::format("s{}", i + 1);
        std::error_code ec;
        std::filesystem::create_symlink(target, d.path() / fmt::format("s{}", i), ec);
        ASSERT_FALSE(ec) << ec.message();
    }
    const auto root = os::throw_if_error(open_root(d.path()));

    const auto opened = root.open("s0/file", { os::sys::open_flag{ }, os::sys::access_mode::path });
    ASSERT_FALSE(opened);
    EXPECT_EQ(opened.error(), std::errc::too_many_symbolic_link_levels);

    const auto created = root.create_file("s0/newfile");
    ASSERT_FALSE(created);
    EXPECT_EQ(created.error(), std::errc::too_many_symbolic_link_levels);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "real" / "newfile"));

    const auto removed = root.remove_file("s0/file");
    ASSERT_FALSE(removed);
    EXPECT_EQ(removed.error(), std::errc::too_many_symbolic_link_levels);

    const auto directories = root.create_directories("s0/newdir");
    ASSERT_FALSE(directories);
    EXPECT_EQ(directories.error(), std::errc::too_many_symbolic_link_levels);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "real" / "newdir"));
}

} // namespace
} // namespace linyaps_box::test::rootfs
