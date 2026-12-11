// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/log/sink_factory.h"

#include "linyaps_box/log/sinks/file_sink.h"
#include "linyaps_box/log/sinks/stderr_sink.h"
#include "linyaps_box/log/sinks/syslog_sink.h"
#include "linyaps_box/os/fs.h"

#ifdef LINYAPS_BOX_ENABLE_SYSTEMD_INTEGRATION
#  include "linyaps_box/log/sinks/journald_sink.h"
#endif

#include <filesystem>
#include <stdexcept>
#include <utility>

namespace {

auto open_log_file(const std::string &path) -> linyaps_box::os::file_descriptor
{
    constexpr auto file_log_flag =
      linyaps_box::os::sys::open_option{ linyaps_box::os::sys::open_flag::cloexec
                                           | linyaps_box::os::sys::open_flag::append
                                           | linyaps_box::os::sys::open_flag::create,
                                         linyaps_box::os::sys::access_mode::write_only };
    constexpr auto file_log_perm =
      std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;

    return linyaps_box::os::throw_if_error(
      linyaps_box::os::open(std::filesystem::path{ path }, file_log_flag, file_log_perm));
}

} // namespace

namespace linyaps_box::log {

auto make_sink(sink_spec spec, output_format fmt, bool cee_syslog) -> std::unique_ptr<sink>
{
    switch (spec.type) {
    case sink_spec::kind::stderr_:
        return std::make_unique<stderr_sink>(stderr_spec{ }, fmt);
    case sink_spec::kind::file:
        return std::make_unique<file_sink>(file_spec{ open_log_file(spec.target) }, fmt);
    case sink_spec::kind::syslog:
        return std::make_unique<syslog_sink>(syslog_spec{ std::move(spec.target), cee_syslog },
                                             fmt);
    case sink_spec::kind::journald:
#ifdef LINYAPS_BOX_ENABLE_SYSTEMD_INTEGRATION
        return std::make_unique<journald_sink>(journald_spec{ std::move(spec.target) }, fmt);
#else
        break;
#endif
    }

    throw std::runtime_error(fmt::format("unsupported log destination: {}", spec.target));
}

auto make_sink(std::string_view log_dest, output_format fmt, bool cee_syslog)
  -> std::unique_ptr<sink>
{
    auto spec = sink_spec::parse(log_dest);
    if (!spec) {
        throw std::runtime_error(fmt::format("unknown log destination: {}", log_dest));
    }
    return make_sink(std::move(*spec), fmt, cee_syslog);
}

} // namespace linyaps_box::log
