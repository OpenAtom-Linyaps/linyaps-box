// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "temp_dir.h"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>

namespace linyaps_box::test {

TempDir::TempDir()
{
    auto pattern = (std::filesystem::temp_directory_path() / "linyaps-box-test-XXXXXX").string();
    const auto *created = ::mkdtemp(pattern.data());
    if (created == nullptr) {
        throw std::system_error{ errno, std::generic_category(), "mkdtemp" };
    }
    path_ = created;
}

TempDir::~TempDir() noexcept
{
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
    if (ec) {
        std::cerr << "Failed to remove test directory " << path_ << ": " << ec.message() << '\n';
    }
}

auto TempDir::write(const std::filesystem::path &name, std::string_view contents) const
  -> std::filesystem::path
{
    const auto file = path_ / name;
    write_file(file, contents);
    return file;
}

void write_file(const std::filesystem::path &path, std::string_view contents)
{
    std::ofstream file{ path, std::ios::binary };
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file << contents;
    file.close();
}

} // namespace linyaps_box::test
