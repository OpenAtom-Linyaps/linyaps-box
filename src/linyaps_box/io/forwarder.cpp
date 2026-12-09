// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/io/forwarder.h"

#include "linyaps_box/log/macro.h"
#include "linyaps_box/os/io.h"
#include "linyaps_box/utils/utils.h"

#include <algorithm>
#include <cstddef>

namespace linyaps_box::io {

static constexpr std::size_t default_bytes_quota{ static_cast<std::size_t>(16 * 1024) };

Forwarder::Forwarder(Epoll &poller, std::size_t buffer_size)
    : rb(infra::ring_buffer::create(buffer_size))
    , poller(poller)
{
}

auto Forwarder::set_src(os::file_descriptor_ref src) -> void
{
    src_.fd = src;
    const auto ev = EPOLLIN | EPOLLET;

    src_.pollable = poller.get().add(*src_.fd, ev);

    LINYAPS_BOX_LOG_DEBUG("Forwarder: Source fd: {}, pollable: {}", src_.fd->get(), src_.pollable);
}

auto Forwarder::set_dst(os::file_descriptor_ref dst) -> void
{
    dst_.fd = dst;
    const uint32_t ev = EPOLLOUT | EPOLLET;

    dst_.pollable = poller.get().add(*dst_.fd, ev);

    LINYAPS_BOX_LOG_DEBUG("Forwarder: Destination fd: {}, pollable: {}",
                          dst_.fd->get(),
                          dst_.pollable);
}

auto Forwarder::drive() -> bool
{
    auto io_quota{ default_bytes_quota };
    bool is_completely_blocked{ false };

    while (io_quota > 0) {
        const auto quota_before = io_quota;

        const auto read_would_block = pull(io_quota);
        const auto write_would_block = push(io_quota);

        const auto cannot_read = read_would_block || rb->full();
        const auto cannot_write = write_would_block || rb->empty();

        if (cannot_read && cannot_write) {
            is_completely_blocked = true;
            break;
        }

        if (io_quota == quota_before) {
            break;
        }
    }

    return !is_completely_blocked;
}

auto Forwarder::pull(std::size_t &bytes_quota) -> bool
{
    if (bytes_quota == 0) {
        return false;
    }

    while (bytes_quota > 0 && !rb->full()) {
        auto *ptr = rb->get_write_ptr();
        const utils::span<std::byte> span(ptr, rb->free_space());

        const auto result = os::read(*src_.fd, span);
        if (!result) {
            if (result.error() == std::errc::resource_unavailable_try_again) {
                return true;
            }

            if (UNLIKELY(result.error() != std::errc::io_error
                         && result.error() != std::errc::connection_reset)) {
                throw std::system_error(result.error(), "forwarder read");
            }

            mark_src_eof();
            break;
        }

        const auto bytes_read = *result;
        if (bytes_read == 0) {
            mark_src_eof();
            break;
        }

        rb->advance_head(bytes_read);
        bytes_quota -= std::min(bytes_quota, bytes_read);
    }

    return false;
}

auto Forwarder::push(std::size_t &bytes_quota) -> bool
{
    if (bytes_quota == 0) {
        return false;
    }

    bool partial_written{ false };
    while (!rb->empty()) {
        if (bytes_quota == 0 && !partial_written) {
            break;
        }

        auto *ptr = rb->get_read_ptr();
        const utils::span<const std::byte> span(ptr, rb->size());

        const auto result = os::write(*dst_.fd, span);
        if (!result) {
            if (result.error() == std::errc::resource_unavailable_try_again) {
                return true;
            }

            if (UNLIKELY(result.error() != std::errc::broken_pipe
                         && result.error() != std::errc::connection_reset
                         && result.error() != std::errc::not_connected
                         && result.error() != std::errc::io_error)) {
                throw std::system_error(result.error(), "forwarder write");
            }

            mark_dst_failed();
            rb->clear();
            return true;
        }

        const auto bytes_written = *result;
        if (bytes_written == 0) {
            break;
        }

        rb->advance_tail(bytes_written);
        bytes_quota -= std::min(bytes_quota, bytes_written);
        partial_written = (bytes_written < span.size());
    }

    return false;
}

Forwarder::~Forwarder() noexcept
{
    try {
        if (src_.fd.has_value() && src_.pollable) {
            this->poller.get().remove(*src_.fd);
        }
    } catch (const std::exception &e) {
        LINYAPS_BOX_LOG_ERROR("Failed to remove source fd {} from epoll: {}",
                              src_.fd->get(),
                              e.what());
    }

    try {
        if (dst_.fd.has_value() && dst_.pollable) {
            this->poller.get().remove(*dst_.fd);
        }
    } catch (const std::exception &e) {
        LINYAPS_BOX_LOG_ERROR("Failed to remove destination fd {} from epoll: {}",
                              dst_.fd->get(),
                              e.what());
    }
}

} // namespace linyaps_box::io
