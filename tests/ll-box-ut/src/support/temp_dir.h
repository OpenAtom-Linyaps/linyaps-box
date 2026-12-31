// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string_view>

namespace linyaps_box::test {

class TempDir
{
public:
    TempDir();
    ~TempDir() noexcept;

    TempDir(const TempDir &) = delete;
    TempDir(TempDir &&) = delete;
    TempDir &operator=(const TempDir &) = delete;
    TempDir &operator=(TempDir &&) = delete;

    [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & { return path_; }

    [[nodiscard]] auto write(const std::filesystem::path &name, std::string_view contents) const
      -> std::filesystem::path;

private:
    std::filesystem::path path_;
};

void write_file(const std::filesystem::path &path, std::string_view contents);

} // namespace linyaps_box::test
