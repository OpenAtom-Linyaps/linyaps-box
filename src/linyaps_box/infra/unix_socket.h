// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/file_describer.h"
#include "linyaps_box/os/net.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <utility>
#include <vector>

namespace linyaps_box::infra {

inline constexpr std::size_t kMaxScmFds = 16;

struct recv_result
{
    std::vector<os::file_descriptor> fds;
    std::size_t bytes;
};

class unix_socket
{
public:
    static unix_socket connect(const std::filesystem::path &path);

    unix_socket(const unix_socket &) = delete;
    auto operator=(const unix_socket &) -> unix_socket & = delete;

    unix_socket(unix_socket &&other) noexcept = default;
    auto operator=(unix_socket &&other) noexcept -> unix_socket & = default;

    ~unix_socket() = default;

    [[nodiscard]] auto valid() const noexcept -> bool { return fd_ && fd_->valid(); }

    [[nodiscard]] auto release() && noexcept -> int;

    auto close() & noexcept -> void { fd_.reset(); }

    [[nodiscard]] auto fd() const & -> os::file_descriptor_ref;

    [[nodiscard]] auto fd() const && = delete;

    [[nodiscard]] auto send(utils::span<const std::byte> data) const -> os::Result<std::size_t>;

    [[nodiscard]] auto
    recv(utils::span<std::byte> buf,
         utils::bitflags<os::sys::recv_flag> flags = os::sys::recv_flag::none) const
      -> os::Result<std::size_t>;

    [[nodiscard]] auto send_fd(os::file_descriptor_ref fd) const -> os::Result<void>;

    [[nodiscard]] auto recv_fd() const -> os::file_descriptor;

    [[nodiscard]] auto send_data_with_fds(utils::span<const std::byte> data,
                                          utils::span<const os::file_descriptor_ref> fds) const
      -> os::Result<std::size_t>;

    [[nodiscard]] auto recv_data_with_fds(utils::span<std::byte> data) const
      -> os::Result<recv_result>;

    static auto create_pair(os::sys::socket_type type, os::sys::socket_flag flag)
      -> std::pair<unix_socket, unix_socket>;

private:
    explicit unix_socket(os::file_descriptor fd);

    std::optional<os::file_descriptor> fd_;
};

} // namespace linyaps_box::infra
