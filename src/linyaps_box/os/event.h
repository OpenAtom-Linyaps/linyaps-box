// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/file_describer.h"
#include "linyaps_box/os/result.h"
#include "linyaps_box/utils/enum_traits.h"
#include "linyaps_box/utils/span.h"

#include <sys/epoll.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace linyaps_box::os {

namespace sys {

enum class epoll_create_flag : std::uint32_t {
    cloexec = EPOLL_CLOEXEC,
};
LINYAPS_ENABLE_BITMASK_ENUM(epoll_create_flag);
LINYAPS_REGISTER_ENUM_TABLE(epoll_create_flag, 1, { epoll_create_flag::cloexec, "EPOLL_CLOEXEC" })

enum class epoll_event_flag : std::uint32_t {
    in = EPOLLIN,
    out = EPOLLOUT,
    pri = EPOLLPRI,
    err = EPOLLERR,
    hup = EPOLLHUP,
    rdnorm = EPOLLRDNORM,
    rdband = EPOLLRDBAND,
    wrnorm = EPOLLWRNORM,
    wrband = EPOLLWRBAND,
    msg = EPOLLMSG,
    rdhup = EPOLLRDHUP,
    et = EPOLLET,
    oneshot = EPOLLONESHOT,
    wakeup = EPOLLWAKEUP,
    exclusive = EPOLLEXCLUSIVE,
};
LINYAPS_ENABLE_BITMASK_ENUM(epoll_event_flag);
LINYAPS_REGISTER_ENUM_TABLE(epoll_event_flag,
                            15,
                            { epoll_event_flag::in, "EPOLLIN" },
                            { epoll_event_flag::out, "EPOLLOUT" },
                            { epoll_event_flag::pri, "EPOLLPRI" },
                            { epoll_event_flag::err, "EPOLLERR" },
                            { epoll_event_flag::hup, "EPOLLHUP" },
                            { epoll_event_flag::rdnorm, "EPOLLRDNORM" },
                            { epoll_event_flag::rdband, "EPOLLRDBAND" },
                            { epoll_event_flag::wrnorm, "EPOLLWRNORM" },
                            { epoll_event_flag::wrband, "EPOLLWRBAND" },
                            { epoll_event_flag::msg, "EPOLLMSG" },
                            { epoll_event_flag::rdhup, "EPOLLRDHUP" },
                            { epoll_event_flag::et, "EPOLLET" },
                            { epoll_event_flag::oneshot, "EPOLLONESHOT" },
                            { epoll_event_flag::wakeup, "EPOLLWAKEUP" },
                            { epoll_event_flag::exclusive, "EPOLLEXCLUSIVE" })

} // namespace sys

[[nodiscard]] auto epoll_create(utils::bitflags<sys::epoll_create_flag> flags) noexcept
  -> Result<file_descriptor>;

[[nodiscard]] auto epoll_add(file_descriptor_ref efd,
                             file_descriptor_ref sfd,
                             std::uint64_t token,
                             utils::bitflags<sys::epoll_event_flag> flags) noexcept -> Result<void>;

[[nodiscard]] auto epoll_delete(file_descriptor_ref efd, file_descriptor_ref sfd) noexcept
  -> Result<void>;

[[nodiscard]] auto epoll_modify(file_descriptor_ref efd,
                                file_descriptor_ref sfd,
                                std::uint64_t token,
                                utils::bitflags<sys::epoll_event_flag> flags) noexcept
  -> Result<void>;

// nullopt blocks indefinitely.
// Note: this call will return EINTR, so the driver can re-evaluate its deadlines.
[[nodiscard]] auto epoll_wait(file_descriptor_ref efd,
                              utils::span<struct epoll_event> events,
                              std::optional<std::chrono::milliseconds> timeout) noexcept
  -> Result<std::size_t>;

} // namespace linyaps_box::os
