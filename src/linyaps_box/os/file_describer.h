// SPDX-FileCopyrightText: 2022-2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

namespace linyaps_box::os {

class file_descriptor;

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

    [[nodiscard]] auto valid() const && = delete;

    [[nodiscard]] auto get() const & noexcept -> int { return fd_; }

    [[nodiscard]] auto get() const && = delete;

    [[nodiscard]] auto ref() const & noexcept -> file_descriptor_ref { return *this; }

    [[nodiscard]] auto ref() const && = delete;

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
