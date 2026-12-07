// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/os/event.h"

#include "linyaps_box/utils/utils.h"

#include <algorithm>
#include <cerrno>
#include <limits>

namespace linyaps_box::os {

auto epoll_create(utils::bitflags<sys::epoll_create_flag> flags) noexcept -> Result<file_descriptor>
{
    const auto ret = ::epoll_create1(static_cast<int>(flags.to_raw()));
    if (UNLIKELY(ret < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return file_descriptor{ ret };
}

auto epoll_add(file_descriptor_ref efd,
               file_descriptor_ref sfd,
               std::uint64_t token,
               utils::bitflags<sys::epoll_event_flag> flags) noexcept -> Result<void>
{
    struct epoll_event event{ };
    event.events = flags.to_raw();
    event.data.u64 = token;
    if (UNLIKELY(::epoll_ctl(efd.get(), EPOLL_CTL_ADD, sfd.get(), &event) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto epoll_delete(file_descriptor_ref efd, file_descriptor_ref sfd) noexcept -> Result<void>
{
    if (UNLIKELY(::epoll_ctl(efd.get(), EPOLL_CTL_DEL, sfd.get(), nullptr) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto epoll_modify(file_descriptor_ref efd,
                  file_descriptor_ref sfd,
                  std::uint64_t token,
                  utils::bitflags<sys::epoll_event_flag> flags) noexcept -> Result<void>
{
    struct epoll_event event{ };
    event.events = flags.to_raw();
    event.data.u64 = token;
    if (UNLIKELY(::epoll_ctl(efd.get(), EPOLL_CTL_MOD, sfd.get(), &event) < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return { };
}

auto epoll_wait(file_descriptor_ref efd,
                utils::span<struct epoll_event> events,
                std::optional<std::chrono::milliseconds> timeout) noexcept -> Result<std::size_t>
{
    const auto native_timeout = timeout
      ? static_cast<int>(
          std::clamp<std::chrono::milliseconds::rep>(timeout->count(),
                                                     0,
                                                     std::numeric_limits<int>::max()))
      : -1;

    const auto ret =
      ::epoll_wait(efd.get(), events.data(), static_cast<int>(events.size()), native_timeout);
    if (UNLIKELY(ret < 0)) {
        return unexpected{ make_error_code(errno) };
    }

    return static_cast<std::size_t>(ret);
}

} // namespace linyaps_box::os
