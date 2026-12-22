// SPDX-FileCopyrightText: 2022-2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

namespace linyaps_box::os {

class file_descriptor;

// Borrows a nonnegative descriptor. The caller keeps its owner alive and must
// not close or replace the descriptor while the borrow is in use.
class file_descriptor_ref
{
public:
    file_descriptor_ref(const file_descriptor &fd); // NOLINT
    file_descriptor_ref(const file_descriptor &&) = delete;

    [[nodiscard]] static auto borrow(int fd) -> file_descriptor_ref;

    [[nodiscard]] constexpr auto get() const noexcept -> int { return fd_; }

    constexpr auto operator==(file_descriptor_ref other) const noexcept -> bool
    {
        return fd_ == other.fd_;
    }

    constexpr auto operator!=(file_descriptor_ref other) const noexcept -> bool
    {
        return fd_ != other.fd_;
    }

private:
    explicit constexpr file_descriptor_ref(int fd) noexcept
        : fd_(fd)
    {
    }

    int fd_;
};

// Adopts sole ownership of a nonnegative descriptor; never adopts AT_FDCWD.
// Only moving or releasing leaves an owner empty. Use optional for absence.
// Move assignment closes the old destination immediately and empties the source;
// borrows of the old destination are invalidated. Self-move preserves ownership.
// Destruction closes once, preserves errno and discards close errors. Use the
// consuming os::close operation when the caller needs to observe close errors.
class file_descriptor
{
public:
    explicit file_descriptor(int fd);
    ~file_descriptor() noexcept;

    file_descriptor(const file_descriptor &) = delete;
    auto operator=(const file_descriptor &) -> file_descriptor & = delete;
    file_descriptor(file_descriptor &&other) noexcept;
    auto operator=(file_descriptor &&other) noexcept -> file_descriptor &;

    [[nodiscard]] auto valid() const & noexcept -> bool { return fd_ >= 0; }

    auto valid() const && = delete;

    [[nodiscard]] auto get() const & noexcept -> int { return fd_; }

    auto get() const && = delete;

    [[nodiscard]] auto ref() const & -> file_descriptor_ref { return *this; }

    auto ref() const && = delete;
    [[nodiscard]] auto release() && noexcept -> int;

private:
    int fd_;
};

constexpr auto format_as(file_descriptor_ref fd) noexcept -> int
{
    return fd.get();
}

inline auto format_as(const file_descriptor &fd) noexcept -> int
{
    return fd.get();
}

} // namespace linyaps_box::os
