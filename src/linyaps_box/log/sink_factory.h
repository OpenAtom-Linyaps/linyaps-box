// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/log/backend.h"
#include "linyaps_box/log/sink_spec.h"

#include <memory>

namespace linyaps_box::log {

[[nodiscard]] auto make_sink(sink_spec spec, output_format fmt, bool cee_syslog)
  -> std::unique_ptr<sink>;

} // namespace linyaps_box::log
