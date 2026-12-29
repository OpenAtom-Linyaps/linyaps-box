// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/fs.h"

#include <cstdint>
#include <filesystem>

namespace linyaps_box::infra::detail {

enum class fallback_policy : std::uint8_t {
    enosys_only,
    probe_eperm,
    probe_permission,
};

struct lookup_attempt
{
    os::Result<os::file_descriptor> entry;
    bool fallback{ false };
};

[[nodiscard]] auto try_kernel(const os::dir_fd &dir,
                              const os::dir_fd &probe_root,
                              const std::filesystem::path &path,
                              const os::sys::open_how &how,
                              fallback_policy policy) noexcept -> lookup_attempt;

[[nodiscard]] auto try_kernel(const os::dir_fd &dir,
                              const std::filesystem::path &path,
                              const os::sys::open_how &how,
                              fallback_policy policy) noexcept -> lookup_attempt;

[[nodiscard]] auto pin_component(os::file_descriptor_ref parent,
                                 const std::filesystem::path &name,
                                 bool require_directory = false) noexcept
  -> os::Result<os::file_descriptor>;

} // namespace linyaps_box::infra::detail
