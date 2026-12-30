// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/fs.h"
#include "linyaps_box/os/result.h"

#include <filesystem>
#include <optional>
#include <utility>

namespace linyaps_box::infra {

namespace detail {
class proc_lookup;
} // namespace detail

// Owns a trusted procfs root. Its PID view may differ from the current PID namespace.
class procfs
{
public:
    [[nodiscard]] static auto open() -> os::Result<procfs>;
    [[nodiscard]] auto duplicate() const -> os::Result<procfs>;

    [[nodiscard]] auto
    lookup_self_file(const std::filesystem::path &relative,
                     os::sys::access_mode mode = os::sys::access_mode::read_only) const
      -> os::Result<std::optional<os::file_descriptor>>;

private:
    friend class detail::proc_lookup;

    explicit procfs(os::dir_fd root) noexcept
        : root_(std::move(root))
    {
    }

    [[nodiscard]] static auto capture(os::file_descriptor fd) -> os::Result<procfs>;

    os::dir_fd root_;
};

} // namespace linyaps_box::infra
