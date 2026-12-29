// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/infra/procfs/process.h"
#include "linyaps_box/os/file_describer.h"
#include "linyaps_box/os/result.h"
#include "linyaps_box/os/signal.h"

#include <optional>
#include <utility>

#include <sys/types.h>

namespace linyaps_box::infra {

class process_handle
{
public:
    [[nodiscard]] static auto open(pid_t pid) -> os::Result<process_handle>;

    [[nodiscard]] auto valid() const noexcept -> bool { return proc_fd_.valid(); }

    [[nodiscard]] auto status() const noexcept -> os::Result<process_stat>;

    auto send_signal(os::signal_number sig) noexcept -> os::Result<void>;

    [[nodiscard]] auto pid() const noexcept -> pid_t { return pid_; }

    [[nodiscard]] auto fd() const & -> os::file_descriptor_ref { return proc_fd_.ref(); }

    auto fd() const && = delete;

    process_handle(const process_handle &) = delete;
    auto operator=(const process_handle &) -> process_handle & = delete;

    process_handle(process_handle &&) noexcept = default;
    auto operator=(process_handle &&) noexcept -> process_handle & = default;

    ~process_handle() noexcept = default;

private:
    process_handle(pid_t pid,
                   os::file_descriptor proc_fd,
                   std::optional<os::file_descriptor> pidfd) noexcept
        : pidfd_(std::move(pidfd))
        , proc_fd_(std::move(proc_fd))
        , pid_(pid)
    {
    }

    std::optional<os::file_descriptor> pidfd_;
    os::file_descriptor proc_fd_;
    pid_t pid_;
};

} // namespace linyaps_box::infra
