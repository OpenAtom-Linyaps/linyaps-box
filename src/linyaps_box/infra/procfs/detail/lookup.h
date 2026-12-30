// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/infra/detail/path_lookup.h"
#include "linyaps_box/infra/procfs/procfs.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/os/result.h"

#include <cstdint>
#include <filesystem>
#include <optional>

#include <sys/types.h>

namespace linyaps_box::infra::detail {

class proc_lookup
{
public:
    struct self_fd_directory
    {
        os::dir_fd dir;
        pid_t owner;
    };

    proc_lookup(const procfs &proc, fallback_policy policy) noexcept
        : root_(proc.root_)
        , policy_(policy)
    {
    }

    [[nodiscard]] static auto self_pid(const procfs &proc) -> os::Result<pid_t>;

    [[nodiscard]] static auto open_self_fd_directory(const procfs &proc)
      -> os::Result<self_fd_directory>;

    [[nodiscard]] auto open(const std::filesystem::path &relative, os::sys::open_option option)
      -> os::Result<os::file_descriptor>;

    [[nodiscard]] auto try_open(const std::filesystem::path &relative, os::sys::open_option option)
      -> os::Result<std::optional<os::file_descriptor>>;

private:
    struct legacy_lookup
    {
        enum class source : std::uint8_t { statx, fdinfo };

        os::file_descriptor_ref root;
        pid_t self;
        source backend;
        std::uint64_t mount_id;

        [[nodiscard]] static auto start(os::file_descriptor_ref root) -> os::Result<legacy_lookup>;
        [[nodiscard]] static auto start(os::file_descriptor_ref root, pid_t pid)
          -> os::Result<legacy_lookup>;
        [[nodiscard]] auto read_mount_id(os::file_descriptor_ref fd) const
          -> os::Result<std::uint64_t>;
        [[nodiscard]] auto check_mount(os::file_descriptor_ref fd) const -> os::Result<void>;
        [[nodiscard]] auto pin(os::file_descriptor_ref parent,
                               const std::filesystem::path &name,
                               bool require_directory) const -> os::Result<os::file_descriptor>;
        [[nodiscard]] auto open_self_fd_directory() const -> os::Result<os::dir_fd>;
        [[nodiscard]] auto reopen_regular(os::file_descriptor_ref located,
                                          os::sys::access_mode mode) const
          -> os::Result<os::file_descriptor>;
        [[nodiscard]] auto locate(os::file_descriptor_ref parent,
                                  const std::filesystem::path &relative,
                                  os::sys::open_option option) const
          -> os::Result<std::optional<os::file_descriptor>>;
    };

    [[nodiscard]] auto locate(const os::dir_fd &parent,
                              const std::filesystem::path &relative,
                              os::sys::open_option option)
      -> os::Result<std::optional<os::file_descriptor>>;

    std::optional<legacy_lookup> legacy_;
    std::reference_wrapper<const os::dir_fd> root_;
    fallback_policy policy_;
};

} // namespace linyaps_box::infra::detail
