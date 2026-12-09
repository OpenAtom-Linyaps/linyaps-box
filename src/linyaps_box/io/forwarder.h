// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/infra/ringbuffer.h"
#include "linyaps_box/io/epoll.h"
#include "linyaps_box/os/file_describer.h"

#include <cstddef>
#include <cstdio>
#include <functional>
#include <optional>

namespace linyaps_box::io {

class Forwarder
{
public:
    explicit Forwarder(Epoll &poller, std::size_t buffer_size = BUFSIZ);

    Forwarder(const Forwarder &) = delete;
    Forwarder &operator=(const Forwarder &) = delete;
    Forwarder(Forwarder &&) = delete;
    Forwarder &operator=(Forwarder &&) = delete;

    ~Forwarder() noexcept;

    auto set_src(os::file_descriptor_ref src) -> void;

    [[nodiscard]] auto src() const noexcept -> os::file_descriptor_ref { return *src_.fd; }

    auto set_dst(os::file_descriptor_ref dst) -> void;

    [[nodiscard]] auto dst() const noexcept -> os::file_descriptor_ref { return *dst_.fd; }

    auto mark_src_eof() noexcept -> void { src_eof = true; }

    auto mark_dst_failed() noexcept -> void { dst_failed = true; }

    [[nodiscard]] auto is_finished() const noexcept -> bool
    {
        return (src_eof && buffer_empty()) || dst_failed;
    }

    auto drive() -> bool;

    [[nodiscard]] auto buffer_empty() const noexcept -> bool { return rb ? rb->empty() : true; }

private:
    struct FdContext
    {
        std::optional<os::file_descriptor_ref> fd;
        bool pollable{ false };
    };

    [[nodiscard]] auto pull(std::size_t &bytes_quota) -> bool;
    [[nodiscard]] auto push(std::size_t &bytes_quota) -> bool;

    infra::ring_buffer::ptr rb;
    FdContext src_;
    FdContext dst_;
    std::reference_wrapper<Epoll> poller;
    bool src_eof{ false };
    bool dst_failed{ false };
};

} // namespace linyaps_box::io
