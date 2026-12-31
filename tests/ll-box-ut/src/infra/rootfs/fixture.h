// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/infra/rootfs.h"
#include "support/temp_dir.h"

#include <filesystem>
#include <string>

namespace linyaps_box::test::rootfs {

[[nodiscard]] auto open_root(std::filesystem::path path) -> os::Result<infra::rootfs>;
[[nodiscard]] auto read_text(const std::filesystem::path &path) -> std::string;

struct BasicTree
{
    TempDir root;
    std::filesystem::path base;

    BasicTree();
    void create_dangling_links() const;

    [[nodiscard]] auto open() const -> infra::rootfs { return os::throw_if_error(open_root(base)); }
};

} // namespace linyaps_box::test::rootfs
