// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/log/utils.h"

#ifndef LINYAPS_BOX_DEFAULT_LOG_LEVEL_NAME
#  error "LINYAPS_BOX_DEFAULT_LOG_LEVEL_NAME must be defined at preprocessing time"
#endif

namespace linyaps_box::log {

inline constexpr level default_level = level::LINYAPS_BOX_DEFAULT_LOG_LEVEL_NAME;

} // namespace linyaps_box::log
