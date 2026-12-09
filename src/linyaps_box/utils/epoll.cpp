// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/utils/epoll.h"

#include <system_error>

namespace linyaps_box::utils {

auto epoll_create1(int flags) -> os::file_descriptor
{
    auto ret = ::epoll_create1(flags);
    if (ret < 0) {
        throw std::system_error(errno, std::system_category(), "epoll_create1");
    }

    return os::file_descriptor{ ret };
}

auto epoll_wait(os::file_descriptor_ref efd,
                struct epoll_event *events,
                std::size_t maxevents,
                int timeout) -> unsigned int
{
    while (true) {
        auto ret = ::epoll_wait(efd.get(), events, static_cast<int>(maxevents), timeout);
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }

            throw std::system_error(errno, std::system_category(), "epoll_wait");
        }

        return ret;
    }
}

auto epoll_ctl(os::file_descriptor_ref efd,
               epoll_operation op,
               os::file_descriptor_ref fd,
               struct epoll_event *event) -> void
{
    auto ret = ::epoll_ctl(efd.get(), static_cast<int>(op), fd.get(), event);
    if (ret < 0) {
        throw std::system_error(errno, std::system_category(), "epoll_ctl");
    }
}

} // namespace linyaps_box::utils
