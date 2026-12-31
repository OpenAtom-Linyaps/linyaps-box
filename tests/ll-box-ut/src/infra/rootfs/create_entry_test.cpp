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
#include <utility>
#include <vector>

#include <sys/stat.h>

namespace linyaps_box::test::rootfs {
namespace {

using namespace std::string_literals;

struct CreateSymlinkCase
{
    const char *name;
    std::vector<const char *> paths;
    const char *target{ "/target" };
    enum class Expect : uint8_t {
        success_symlink,
        failure,
        failure_error,
    } expect;
    const char *link_target{ nullptr };
    std::error_code error{ };
    std::function<void(const TempDir &)> prepare{ }; // NOLINT
};
LINYAPS_BOX_NAMED_PRINTER(CreateSymlinkCase)

class VfsCreateSymlink : public ::testing::TestWithParam<CreateSymlinkCase>
{
};

TEST_P(VfsCreateSymlink, Symlink)
{
    const auto &c = GetParam();

    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    if (c.prepare) {
        c.prepare(d);
    }

    for (const auto *path : c.paths) {
        SCOPED_TRACE(path);
        auto r = root.create(path, infra::symlink_spec{ c.target });
        switch (c.expect) {
        case CreateSymlinkCase::Expect::success_symlink: {
            ASSERT_TRUE(r) << path << ": " << r.error().message();
            EXPECT_TRUE(std::filesystem::is_symlink(d.path() / path)) << path;
            if (c.link_target != nullptr) {
                std::error_code ec;
                const auto target = std::filesystem::read_symlink(d.path() / path, ec);
                ASSERT_FALSE(ec);
                EXPECT_EQ(target, c.link_target);
            }
        } break;
        case CreateSymlinkCase::Expect::failure: {
            EXPECT_FALSE(r) << path << " should be rejected";
        } break;
        case CreateSymlinkCase::Expect::failure_error: {
            ASSERT_FALSE(r) << path;
            EXPECT_EQ(r.error(), c.error) << path << ": " << r.error().message();
        } break;
        }
    }
}

auto get_create_symlink_testcases() noexcept -> const std::vector<CreateSymlinkCase> &
{
    const static std::vector<CreateSymlinkCase> create_symlink_cases{
        {
          "SymlinkSuccess",
          { "mylink", "b/c//foobar" },
          "/target",
          CreateSymlinkCase::Expect::success_symlink,
          "/target",
          { },
          [](const TempDir &d) {
              std::filesystem::create_directories(d.path() / "b" / "c");
          },
        },
        {
          "SymlinkInvalidShape",
          { "mylink/", "foobar/.", "foobar/..", "/" },
          "/target",
          CreateSymlinkCase::Expect::failure_error,
          nullptr,
          std::make_error_code(std::errc::invalid_argument),
        },
        { "SymlinkRootPathVariants", { ".", ".." }, "/target", CreateSymlinkCase::Expect::failure },
    };

    return create_symlink_cases;
}

INSTANTIATE_TEST_SUITE_P(CreateSymlinkCases,
                         VfsCreateSymlink,
                         ::testing::ValuesIn(get_create_symlink_testcases()),
                         [](const ::testing::TestParamInfo<CreateSymlinkCase> &info) {
                             return std::string{ info.param.name };
                         });

struct CreateHardlinkCase
{
    const char *name;
    std::vector<std::pair<const char *, const char *>> links;
    enum class Expect : uint8_t {
        success,
        failure,
        failure_error,
        failure_one_of,
    } expect;
    std::error_code error{ };
    std::vector<std::error_code> errors{ };          // NOLINT
    std::function<void(const TempDir &)> prepare{ }; // NOLINT
};
LINYAPS_BOX_NAMED_PRINTER(CreateHardlinkCase)

class VfsCreateHardlink : public ::testing::TestWithParam<CreateHardlinkCase>
{
};

TEST_P(VfsCreateHardlink, Hardlink)
{
    const auto &c = GetParam();

    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    if (c.prepare) {
        c.prepare(d);
    }

    for (const auto &[dst, target] : c.links) {
        SCOPED_TRACE(std::string{ dst } + " -> " + target);
        auto r = root.create(dst, infra::hardlink_spec{ target });
        switch (c.expect) {
        case CreateHardlinkCase::Expect::success: {
            ASSERT_TRUE(r) << r.error().message();
            constexpr auto flags = os::sys::at_flag::symlink_nofollow;
            const auto source = os::fstatat(os::at_base::cwd(), d.path() / target, flags);
            const auto link = os::fstatat(os::at_base::cwd(), d.path() / dst, flags);
            ASSERT_TRUE(source) << source.error().message();
            ASSERT_TRUE(link) << link.error().message();
            EXPECT_EQ(link->st_dev, source->st_dev);
            EXPECT_EQ(link->st_ino, source->st_ino);
        } break;
        case CreateHardlinkCase::Expect::failure: {
            EXPECT_FALSE(r) << dst << " -> " << target << " should be rejected";
        } break;
        case CreateHardlinkCase::Expect::failure_error: {
            ASSERT_FALSE(r) << dst << " -> " << target;
            EXPECT_EQ(r.error(), c.error) << dst << ": " << r.error().message();
        } break;
        case CreateHardlinkCase::Expect::failure_one_of: {
            ASSERT_FALSE(r) << dst << " -> " << target;
            bool matched{ false };
            for (const auto &e : c.errors) {
                matched = matched || (r.error() == e);
            }

            EXPECT_TRUE(matched) << dst << ": " << r.error().message();
        } break;
        }
    }
}

auto get_create_hardlink_testcases() noexcept -> const std::vector<CreateHardlinkCase> &
{
    const static std::vector<CreateHardlinkCase> create_hardlink_cases{
        {
          "HardlinkSuccessFamily",
          { { "dst", "src" }, { "b/c//dst", "src" } },
          CreateHardlinkCase::Expect::success,
          { },
          { },
          [](const TempDir &d) {
              write_file(d.path() / "src", "data");
              std::filesystem::create_directories(d.path() / "b" / "c");
          },
        },
        {
          "HardlinkInvalidShape",
          { { "dst", "src/" }, { "dst/", "src" } },
          CreateHardlinkCase::Expect::failure_error,
          std::make_error_code(std::errc::invalid_argument),
          { },
          [](const TempDir &d) {
              write_file(d.path() / "src", "data");
          },
        },
        {
          "HardlinkToSymlink",
          { { "hardlink", "link" } },
          CreateHardlinkCase::Expect::success,
          { },
          { },
          [](const TempDir &d) {
              write_file(d.path() / "target", "data");
              std::filesystem::create_symlink("target", d.path() / "link");
          },
        },
        {
          "HardlinkToDanglingSymlink",
          { { "hardlink", "dangling" } },
          CreateHardlinkCase::Expect::success,
          { },
          { },
          [](const TempDir &d) {
              std::filesystem::create_symlink("nonexistent", d.path() / "dangling");
          },
        },
        {
          "HardlinkToDir",
          { { "hardlink", "mydir" } },
          CreateHardlinkCase::Expect::failure_one_of,
          { },
          {
            std::make_error_code(std::errc::operation_not_permitted),
            std::make_error_code(std::errc::permission_denied),
          },
          [](const TempDir &d) {
              std::filesystem::create_directories(d.path() / "mydir");
          },
        },
    };

    return create_hardlink_cases;
}

INSTANTIATE_TEST_SUITE_P(CreateHardlinkCases,
                         VfsCreateHardlink,
                         ::testing::ValuesIn(get_create_hardlink_testcases()),
                         [](const ::testing::TestParamInfo<CreateHardlinkCase> &info) {
                             return std::string{ info.param.name };
                         });

TEST(VfsWriteContract, CreateRejectsEmbeddedNullInLinkInputs)
{
    TempDir d;
    write_file(d.path() / "src", "data");
    const auto root = os::throw_if_error(open_root(d.path()));
    const auto bad = std::filesystem::path{ "dst\0x"s };

    const auto hard_dst = root.create(bad, infra::hardlink_spec{ "src" });
    ASSERT_FALSE(hard_dst);
    EXPECT_EQ(hard_dst.error(), std::errc::invalid_argument);
    EXPECT_EQ(std::filesystem::symlink_status(d.path() / "dst").type(),
              std::filesystem::file_type::not_found);

    const auto hard =
      root.create("hard", infra::hardlink_spec{ std::filesystem::path{ "src\0x"s } });
    ASSERT_FALSE(hard);
    EXPECT_EQ(hard.error(), std::errc::invalid_argument);
    EXPECT_EQ(std::filesystem::symlink_status(d.path() / "hard").type(),
              std::filesystem::file_type::not_found);

    const auto sym_dst = root.create(bad, infra::symlink_spec{ "/target" });
    ASSERT_FALSE(sym_dst);
    EXPECT_EQ(sym_dst.error(), std::errc::invalid_argument);
    EXPECT_EQ(std::filesystem::symlink_status(d.path() / "dst").type(),
              std::filesystem::file_type::not_found);

    const auto sym =
      root.create("sym", infra::symlink_spec{ std::filesystem::path{ "/tar\0get"s } });
    ASSERT_FALSE(sym);
    EXPECT_EQ(sym.error(), std::errc::invalid_argument);
    EXPECT_EQ(std::filesystem::symlink_status(d.path() / "sym").type(),
              std::filesystem::file_type::not_found);
}

TEST(VfsCreate, Fifo)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    auto r = root.create("myfifo", infra::fifo_spec{ os::default_new_file_perm });
    ASSERT_TRUE(r) << r.error().message();
    auto st = os::fstatat(linyaps_box::os::at_base::cwd(),
                          d.path() / "myfifo",
                          os::sys::at_flag::symlink_nofollow);
    ASSERT_TRUE(st);
    EXPECT_TRUE(S_ISFIFO(st->st_mode));
}

TEST(VfsCreate, FifoRejectsBitsOutsidePermissionMask)
{
    const TempDir d;
    const auto root = os::throw_if_error(open_root(d.path()));
    constexpr auto perm = std::filesystem::perms::unknown;
    auto r = root.create("myfifo", infra::fifo_spec{ perm });
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error(), std::errc::invalid_argument);
    EXPECT_FALSE(std::filesystem::exists(d.path() / "myfifo"));
}

} // namespace
} // namespace linyaps_box::test::rootfs
