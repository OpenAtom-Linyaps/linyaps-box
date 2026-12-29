// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

namespace linyaps_box::infra {

class procfs;

class sysctl
{
public:
    explicit sysctl(const procfs &proc) noexcept
        : proc_(proc)
    {
    }

    sysctl(const procfs &&) = delete;

    [[nodiscard]] auto protected_symlinks() const -> bool;

private:
    const procfs &proc_;
};

} // namespace linyaps_box::infra
