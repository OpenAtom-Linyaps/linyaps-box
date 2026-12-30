// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "gtest_compat.h"
#include "linyaps_box/infra/procfs/procfs.h"
#include "linyaps_box/io/stream.h"
#include "linyaps_box/os/fs.h"

#include <sys/prctl.h>

#include <exception>
#include <filesystem>
#include <string>
#include <system_error>

#include <unistd.h>

namespace linyaps_box::test {
namespace {

TEST(Procfs, SelfFileOutlivesMountHandle)
{
    const auto file = os::throw_if_error(infra::procfs::open().and_then([](infra::procfs proc) {
        return proc.lookup_self_file("status");
    }));
    ASSERT_TRUE(file);
    EXPECT_EQ(os::throw_if_error(os::fcntl_getfd(file->ref())), os::sys::fd_flag::cloexec);
    const auto options = os::throw_if_error(os::fcntl_getfl(file->ref()));
    EXPECT_EQ(options.acc_mode(), os::sys::access_mode::read_only);
    EXPECT_FALSE(os::throw_if_error(io::read_all(file->ref())).empty());
}

TEST(Procfs, ResolvesNestedSelfFile)
{
    const auto proc = os::throw_if_error(infra::procfs::open());
    const auto pid = os::throw_if_error(os::readlinkat(os::at_base::cwd(), "/proc/self"));
    const auto file = os::throw_if_error(proc.lookup_self_file("task/" + pid + "/stat"));
    ASSERT_TRUE(file);
    const auto record = os::throw_if_error(io::read_all(file->ref()));
    EXPECT_EQ(record.substr(0, record.find(' ')), pid);
}

TEST(Procfs, OnlyMissingFinalComponentIsOptional)
{
    const auto proc = os::throw_if_error(infra::procfs::open());
    EXPECT_FALSE(os::throw_if_error(proc.lookup_self_file("task/ll-box-missing")));
    const auto result = proc.lookup_self_file("task/ll-box-missing/stat");
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), std::errc::no_such_file_or_directory);
}

TEST(Procfs, SelfFileRejectsInvalidRelativePaths)
{
    using namespace std::string_literals;
    const auto proc = os::throw_if_error(infra::procfs::open());
    const std::filesystem::path invalid[]{ "",
                                           ".",
                                           "..",
                                           "/status",
                                           "../status",
                                           "task/../status",
                                           "task/./status",
                                           "status/",
                                           "status\0suffix"s };
    for (const auto &name : invalid) {
        SCOPED_TRACE(name.native());
        const auto file = proc.lookup_self_file(name);
        ASSERT_FALSE(file);
        EXPECT_EQ(file.error(), std::errc::invalid_argument);
    }
}

TEST(Procfs, OpensOomScoreAdjustmentWriteOnly)
{
    // A nondumpable process has root-owned proc entries, so an unprivileged
    // process cannot open its own writable proc control files. Restore normal
    // proc ownership just for this test and put the harness state back after.
    const auto previous_dumpable = ::prctl(PR_GET_DUMPABLE);
    ASSERT_NE(previous_dumpable, -1);

    struct dumpable_restore
    {
        int value;

        ~dumpable_restore()
        {
            if (::prctl(PR_SET_DUMPABLE, value) < 0) {
                std::terminate();
            }
        }
    } restore{ previous_dumpable };

    ASSERT_EQ(::prctl(PR_SET_DUMPABLE, 1), 0);

    const auto proc = os::throw_if_error(infra::procfs::open());
    const auto file =
      os::throw_if_error(proc.lookup_self_file("oom_score_adj", os::sys::access_mode::write_only));
    ASSERT_TRUE(file);
    EXPECT_EQ(os::throw_if_error(os::fcntl_getfd(file->ref())), os::sys::fd_flag::cloexec);
    const auto options = os::throw_if_error(os::fcntl_getfl(file->ref()));
    EXPECT_EQ(options.acc_mode(), os::sys::access_mode::write_only);
}

TEST(Procfs, RejectsUnsupportedSelfFileModes)
{
    const auto proc = os::throw_if_error(infra::procfs::open());
    for (const auto mode : { os::sys::access_mode::path, os::sys::access_mode::read_write }) {
        const auto result = proc.lookup_self_file("status", mode);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error(), std::errc::invalid_argument);
    }
}

TEST(Procfs, RejectsDirectoriesAndMagicLinks)
{
    const auto proc = os::throw_if_error(infra::procfs::open());
    EXPECT_FALSE(proc.lookup_self_file("fd"));
    EXPECT_FALSE(proc.lookup_self_file("exe"));
    EXPECT_FALSE(proc.lookup_self_file("root/proc/self/status"));
}

TEST(Procfs, InheritedMountResolvesChildAfterFork)
{
    const auto proc = os::throw_if_error(infra::procfs::open());
    ASSERT_TRUE(os::throw_if_error(proc.lookup_self_file("stat")));
    ASSERT_EXIT(
      {
          const auto file = os::throw_if_error(proc.lookup_self_file("stat"));
          if (!file) {
              _exit(1);
          }
          const auto record = os::throw_if_error(io::read_all(file->ref()));
          const auto pid = os::throw_if_error(os::readlinkat(os::at_base::cwd(), "/proc/self"));
          _exit(record.substr(0, record.find(' ')) == pid ? 0 : 2);
      },
      testing::ExitedWithCode(0),
      "");
}

} // namespace
} // namespace linyaps_box::test
