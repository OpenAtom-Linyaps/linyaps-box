// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/file_describer.h"

#include <sys/epoll.h>

#include <cstddef>
#include <cstdint>

namespace linyaps_box::utils {

enum class epoll_operation : uint8_t {
    add = EPOLL_CTL_ADD,
    modify = EPOLL_CTL_MOD,
    remove = EPOLL_CTL_DEL
};

auto epoll_create1(int flags) -> os::file_descriptor;

[[nodiscard]] auto epoll_wait(os::file_descriptor_ref efd,
                              struct epoll_event *events,
                              std::size_t maxevents,
                              int timeout) -> unsigned int;

auto epoll_ctl(os::file_descriptor_ref efd,
               epoll_operation op,
               os::file_descriptor_ref fd,
               struct epoll_event *event = nullptr) -> void;

} // namespace linyaps_box::utils
