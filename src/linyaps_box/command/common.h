// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/cgroup.h"

#include <filesystem>

// Command headers only need a reference to CLI::App in their declarations.
// Keeping the forward declaration here avoids pulling CLI11 into every
// translation unit that includes a command header.
namespace CLI {
class App;
}

namespace linyaps_box::command {

struct execution_options
{
    std::filesystem::path root;
    cgroup_manager_t manager{ cgroup_manager_t::disabled };
};

} // namespace linyaps_box::command
