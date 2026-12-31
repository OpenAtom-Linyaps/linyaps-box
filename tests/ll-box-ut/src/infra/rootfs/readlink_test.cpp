// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"
#include "gtest_compat.h"
#include "linyaps_box/infra/rootfs.h"

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace linyaps_box::test::rootfs {
namespace {

struct ReadlinkCase
{
    const char *name;
    std::vector<const char *> paths;
    std::error_code error{ };
};
LINYAPS_BOX_NAMED_PRINTER(ReadlinkCase)

class VfsReadlink : public ::testing::TestWithParam<ReadlinkCase>
{
};

TEST_P(VfsReadlink, Readlink)
{
    const auto tree = BasicTree{ };
    tree.create_dangling_links();
    const auto outside = std::filesystem::absolute(tree.root.path() / "target");
    write_file(outside, "outside");
    std::filesystem::create_symlink("../target", tree.base / "escape-link1");
    std::filesystem::create_symlink(outside, tree.base / "escape-link2");
    const auto root = tree.open();
    const auto &c = GetParam();

    for (const auto *path : c.paths) {
        SCOPED_TRACE(path);
        const auto target = root.readlink(path);
        if (c.error) {
            ASSERT_FALSE(target);
            EXPECT_EQ(target.error(), c.error);
        } else {
            ASSERT_TRUE(target) << target.error().message();
            const auto expected = std::filesystem::read_symlink(tree.base / path);
            EXPECT_EQ(target->native(), expected.native());
        }
    }
}

auto get_readlink_testcases() noexcept -> const std::vector<ReadlinkCase> &
{
    const static std::vector<ReadlinkCase> readlink_cases{
        { "ExistingSymlink", { "b-file" } },
        { "AbsoluteSymlink", { "e" } },
        { "DanglingSymlink", { "a-fake1", "loop/link" } },
        { "LoopSymlink", { "loop/basic-loop1" } },
        {
          "NonExistent",
          { "non-exist", "dangling/b/c", "dangling/d/e" },
          std::make_error_code(std::errc::no_such_file_or_directory),
        },
        {
          "NonSymlink",
          { "b/c", "b/c/file", ".", "/" },
          std::make_error_code(std::errc::invalid_argument),
        },
        {
          "ResolvingSymlinks",
          {
            "root-link1",
            "root-link2",
            "link1/target_abs",
            "link1/target_rel",
            "link2/link1_abs",
            "link2/link1_rel",
            "link3/target_abs",
            "link3/target_rel",
          },
        },
        { "EscapeSymlink", { "escape-link1", "escape-link2" } },
        { "DeepDangling", { "dangling/a", "dangling/c", "dangling/e", "dangling/g" } },
    };

    return readlink_cases;
}

INSTANTIATE_TEST_SUITE_P(ReadlinkCases,
                         VfsReadlink,
                         ::testing::ValuesIn(get_readlink_testcases()),
                         [](const ::testing::TestParamInfo<ReadlinkCase> &info) {
                             return std::string{ info.param.name };
                         });

} // namespace
} // namespace linyaps_box::test::rootfs
