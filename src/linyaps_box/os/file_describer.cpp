// SPDX-FileCopyrightText: 2022-2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/os/file_describer.h"

#include "linyaps_box/utils/utils.h"

#include <cerrno>
#include <stdexcept>
#include <utility>

#include <unistd.h>

namespace linyaps_box::os {

file_descriptor::file_descriptor(int fd)
    : fd_(fd)
{
    if (UNLIKELY(fd < 0)) {
        throw std::invalid_argument("cannot own a negative file descriptor");
    }
}

file_descriptor::~file_descriptor() noexcept
{
    if (LIKELY(fd_ >= 0)) {
        const auto saved_errno = errno;
        // Linux releases the descriptor even when close reports EINTR or an
        // I/O error. Never retry: the number may already have been reused.
        const auto fd = std::exchange(fd_, -1);
        ::close(fd);
        errno = saved_errno;
    }
}

file_descriptor::file_descriptor(file_descriptor &&other) noexcept
    : fd_(std::exchange(other.fd_, -1))
{
}

auto file_descriptor::operator=(file_descriptor &&other) noexcept -> file_descriptor &
{
    if (this != &other) {
        const file_descriptor previous{ std::move(*this) };
        fd_ = std::exchange(other.fd_, -1);
    }

    return *this;
}

auto file_descriptor::release() && noexcept -> int
{
    return std::exchange(fd_, -1);
}

file_descriptor_ref::file_descriptor_ref(const file_descriptor &fd)
    : fd_(fd.get())
{
    if (UNLIKELY(fd_ < 0)) {
        throw std::logic_error("cannot borrow an empty file descriptor owner");
    }
}

auto file_descriptor_ref::borrow(int fd) -> file_descriptor_ref
{
    if (UNLIKELY(fd < 0)) {
        throw std::invalid_argument("cannot borrow a negative file descriptor");
    }

    return file_descriptor_ref{ fd };
}

} // namespace linyaps_box::os
