// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "fixture.h"

#include "linyaps_box/infra/procfs/procfs.h"
#include "linyaps_box/io/stream.h"

#include <utility>

namespace linyaps_box::test::rootfs {

auto open_root(std::filesystem::path path) -> os::Result<infra::rootfs>
{
    return infra::procfs::open().and_then([&](infra::procfs proc) {
        return infra::rootfs::open(std::move(path), std::move(proc));
    });
}

auto read_text(const std::filesystem::path &p) -> std::string
{
    return os::throw_if_error(io::read_all(p));
}

BasicTree::BasicTree()
    : base{ root.path() / "base" }
{
    std::filesystem::create_directories(base);

    std::filesystem::create_directories(base / "a");
    std::filesystem::create_directories(base / "b/c/d/e/f");
    std::filesystem::create_directories(base / "target");
    std::filesystem::create_directories(base / "link1");
    std::filesystem::create_directories(base / "link2");
    std::filesystem::create_directories(base / "link3");
    std::filesystem::create_directories(base / "loop");
    std::filesystem::create_directories(base / "deep-rmdir" / "a" / "b" / "c");
    std::filesystem::create_directories(base / "deep-rmdir" / "x" / "y" / "z");

    write_file(base / "b/c/file", "file content");

    std::filesystem::create_symlink("/b/c/d/e", base / "e");
    std::filesystem::create_symlink("b/c/file", base / "b-file");
    std::filesystem::create_symlink("/", base / "root-link1");
    std::filesystem::create_symlink("/..", base / "root-link2");
    std::filesystem::create_symlink("a/fake", base / "a-fake1");
    std::filesystem::create_symlink("a/fake/foo/bar/..", base / "a-fake2");
    std::filesystem::create_symlink("a/fake/../../b", base / "a-fake3");
    std::filesystem::create_symlink("/target", base / "link1" / "target_abs");
    std::filesystem::create_symlink("../target", base / "link1" / "target_rel");
    std::filesystem::create_symlink("/link1", base / "link2" / "link1_abs");
    std::filesystem::create_symlink("../link1", base / "link2" / "link1_rel");
    std::filesystem::create_symlink("/link2/link1_rel/target_rel", base / "link3" / "target_abs");
    std::filesystem::create_symlink("../link2/link1_rel/target_rel", base / "link3" / "target_rel");

    std::filesystem::create_symlink("a", base / "loop" / "link");
    std::filesystem::create_symlink("basic-loop1", base / "loop" / "basic-loop1");
    std::filesystem::create_symlink("/loop/basic-loop2", base / "loop" / "basic-loop2");
    std::filesystem::create_symlink("../loop/basic-loop3", base / "loop" / "basic-loop3");
}

void BasicTree::create_dangling_links() const
{
    std::filesystem::create_directory(base / "dangling");
    std::filesystem::create_symlink("../a-fake1", base / "dangling/a");
    std::filesystem::create_symlink("missing", base / "dangling/b");
    std::filesystem::create_symlink("b/c", base / "dangling/c");
    std::filesystem::create_symlink("/missing", base / "dangling/d");
    std::filesystem::create_symlink("d/e", base / "dangling/e");
    std::filesystem::create_symlink("e", base / "dangling/g");
}

} // namespace linyaps_box::test::rootfs
