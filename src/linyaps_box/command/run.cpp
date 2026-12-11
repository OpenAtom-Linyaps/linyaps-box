// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/command/run.h"

#include "linyaps_box/runtime.h"
#include "linyaps_box/status_directory_manager.h"
#include "linyaps_box/utils/utils.h"

#include <CLI/CLI.hpp>

#include <utility>

namespace linyaps_box::command {

auto run_command::configure(CLI::App &cmd) & -> void
{
    cmd.add_option("CONTAINER", ID, "The container ID")->required();
    cmd.add_option("-b,--bundle", bundle, "Path to the OCI bundle")
      ->option_text("PATH")
      ->default_str(".")
      ->check(CLI::ExistingDirectory);
    cmd.add_option("-f,--config", config, "Override the configuration file to use")
      ->type_name("FILE")
      ->default_str("config.json");
    cmd
      .add_option("--preserve-fds",
                  preserve_fds,
                  "Pass N additional file descriptors to the container")
      ->option_text("N")
      ->check(CLI::NonNegativeNumber)
      ->default_val(0);
    cmd
      .add_option("--console-socket",
                  console_socket,
                  "Path to an unix socket that will receive the master end of the console's "
                  "pseudoterminal")
      ->option_text("SOCKET");
}

auto run_command::execute(const execution_options &execution) && -> int
{
    status_directory_manager mgr(execution.root);
    runtime_t runtime(std::move(mgr));
    const create_container_options_t create_container_options{
        execution.manager,
        ID,
        bundle,
        config,
    };
    auto container = runtime.create_container(create_container_options);

    run_container_options_t runtime_options;
    runtime_options.preserve_fds = preserve_fds;

    const auto &cfg = container.get_config();
    if (UNLIKELY(!cfg.process_ || !cfg.root_)) {
        throw std::runtime_error("'process' and 'root' are required for running a container");
    }

    if (container.get_config().process_->terminal && console_socket) {
        runtime_options.console_socket = infra::unix_socket::connect(*console_socket);
    }

    return container.run(std::move(runtime_options));
}

} // namespace linyaps_box::command
