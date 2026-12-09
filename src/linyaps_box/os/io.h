// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/file_describer.h"
#include "linyaps_box/os/result.h"
#include "linyaps_box/utils/enum_traits.h"
#include "linyaps_box/utils/span.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <sys/types.h>
#include <sys/uio.h>

namespace linyaps_box::os {

class io_slice
{
public:
    constexpr io_slice() noexcept = default;
    constexpr io_slice(const io_slice &) = default;
    constexpr io_slice(io_slice &&) noexcept = default;
    constexpr io_slice &operator=(const io_slice &) = default;
    constexpr io_slice &operator=(io_slice &&) noexcept = default;
    ~io_slice() noexcept = default;

    template <typename T>
    constexpr explicit io_slice(utils::span<T> s) noexcept
    {
        static_assert(std::is_const_v<T>, "io_slice only could be construct from a immutable span");
        const auto bytes = utils::as_bytes(s);
        iov_.iov_base = static_cast<void *>(const_cast<std::byte *>(bytes.data()));
        iov_.iov_len = bytes.size();
    }

    [[nodiscard]] constexpr auto ptr() const noexcept -> const void * { return iov_.iov_base; }

    [[nodiscard]] constexpr auto len() const noexcept { return iov_.iov_len; }

    [[nodiscard]] constexpr auto iov() noexcept -> struct iovec * { return &iov_; }

    [[nodiscard]] constexpr auto iov() const noexcept -> const struct iovec * { return &iov_; }

private:
    struct iovec iov_{ };
};

static_assert(sizeof(io_slice) == sizeof(struct iovec), "Size mismatch with struct iovec");
static_assert(alignof(io_slice) == alignof(struct iovec), "Alignment mismatch with struct iovec");
static_assert(std::is_standard_layout_v<io_slice>, "io_slice must be standard layout");

class mutable_io_slice
{
public:
    constexpr mutable_io_slice() noexcept = default;
    constexpr mutable_io_slice(const mutable_io_slice &) = default;
    constexpr mutable_io_slice(mutable_io_slice &&) noexcept = default;
    constexpr mutable_io_slice &operator=(const mutable_io_slice &) = default;
    constexpr mutable_io_slice &operator=(mutable_io_slice &&) noexcept = default;
    ~mutable_io_slice() noexcept = default;

    template <typename T, typename = std::enable_if_t<!std::is_const_v<T>>>
    constexpr explicit mutable_io_slice(utils::span<T> s) noexcept
    {
        auto bytes = utils::as_writable_bytes(s);
        iov_.iov_base = bytes.data();
        iov_.iov_len = bytes.size();
    }

    constexpr explicit operator io_slice() const noexcept
    {
        return io_slice{ utils::span<const std::byte>{
          static_cast<const std::byte *>(iov_.iov_base),
          iov_.iov_len } };
    }

    [[nodiscard]] constexpr auto ptr() const noexcept { return iov_.iov_base; }

    [[nodiscard]] constexpr auto len() const noexcept { return iov_.iov_len; }

    [[nodiscard]] constexpr auto iov() noexcept -> struct iovec * { return &iov_; }

    [[nodiscard]] constexpr auto iov() const noexcept -> const struct iovec * { return &iov_; }

private:
    struct iovec iov_{ };
};

static_assert(sizeof(mutable_io_slice) == sizeof(struct iovec), "Size mismatch with struct iovec");
static_assert(alignof(mutable_io_slice) == alignof(struct iovec),
              "Alignment mismatch with struct iovec");
static_assert(std::is_standard_layout_v<mutable_io_slice>,
              "mutable_io_slice must be standard layout");

namespace sys {

enum class close_range_flag : uint8_t {
    none = 0,

    unshare =
#ifdef CLOSE_RANGE_UNSHARE
      CLOSE_RANGE_UNSHARE
#else
      0x02
#endif
    ,

    // since Linux 5.11
    cloexec =
#ifdef CLOSE_RANGE_CLOEXEC
      CLOSE_RANGE_CLOEXEC
#else
      0x04
#endif
    ,
};
LINYAPS_ENABLE_BITMASK_ENUM(close_range_flag);
LINYAPS_REGISTER_ENUM_TABLE(close_range_flag,
                            3,
                            { close_range_flag::none, "NONE" },
                            { close_range_flag::unshare, "CLOSE_RANGE_UNSHARE" },
                            { close_range_flag::cloexec, "CLOSE_RANGE_CLOEXEC" })

} // namespace sys

[[nodiscard]] auto close(file_descriptor fd) noexcept -> Result<void>;

[[nodiscard]] auto
close_range(unsigned int first,
            unsigned int last,
            utils::bitflags<sys::close_range_flag> flags = sys::close_range_flag::none) noexcept
  -> Result<void>;

auto read(os::file_descriptor_ref fd, utils::span<std::byte> buf) noexcept -> Result<std::size_t>;

auto write(os::file_descriptor_ref fd, utils::span<const std::byte> buf) noexcept
  -> Result<std::size_t>;

} // namespace linyaps_box::os
