// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/command/exec.h"

#include "linyaps_box/runtime.h"
#include "linyaps_box/specconv/capabilities.h"
#include "linyaps_box/status_directory_manager.h"
#include "linyaps_box/utils/environ.h"
#include "linyaps_box/utils/utils.h"

#include <CLI/CLI.hpp>

#include <string>
#include <utility>

namespace linyaps_box::command {

auto exec_command::configure(CLI::App &cmd) & -> void
{
    cmd.positionals_at_end();

    cmd
      .add_option_function<std::string>(
        "-u,--user",
        [this](const std::string &value) {
            const auto spec = linyaps_box::command::parse_user(value);
            if (UNLIKELY(!spec)) {
                throw CLI::ValidationError("--user", "invalid user spec: " + value);
            }

            user = *spec;
        },
        "Specify the user, "
        "for example `1000` for UID=1000 "
        "or `1000:1000` for UID=1000 and GID=1000")
      ->type_name("UID[:GID]");
    cmd.add_option("--cwd", cwd, "Current working directory.")->type_name("PATH");
    cmd
      .add_option("-e,--env",
                  envs,
                  "Environment variables to set, use -e KEY=VALUE -e KEY2=VALUE2 for multiple")
      ->option_text("ENV")
      ->type_size(1)
      ->allow_extra_args(false)
      ->check(
        [](const std::string &str) noexcept -> std::string {
            return linyaps_box::utils::is_invalid_env(str) ? "invalid env: " + str : "";
        },
        "check environment variables is valid or not");
    cmd
      .add_option("--console-socket",
                  console_socket,
                  "Path to an unix socket that will receive the master end of the console's "
                  "pseudoterminal")
      ->type_name("SOCKET");
    cmd.add_flag("-t,--tty", tty, "Allocate a pseudo-TTY");
    cmd
      .add_option("--preserve-fds",
                  preserve_fds,
                  "Pass N additional file descriptors to the container")
      ->option_text("N")
      ->check(CLI::NonNegativeNumber)
      ->default_val(0);

    cmd.add_option("-c,--cap", caps, "Set capabilities")
      ->type_name("CAP")
      ->type_size(1)
      ->allow_extra_args(false)
      ->check([](const std::string &str) -> std::string {
          if (UNLIKELY(!linyaps_box::specconv::to_capability(str))) {
              return "invalid capability: " + str;
          }

          return { };
      });
    cmd.add_flag("--no-new-privs", no_new_privs, "Set the no new privileges value for the process");
    cmd
      .add_option("-p,--process",
                  process_file,
                  "Path to the process.json file to use. "
                  "When given, it is the complete process "
                  "spec: --env/--cwd/-u/-t/--cap/COMMAND are "
                  "ignored")
      ->option_text("FILE")
      ->check(CLI::ExistingFile);
    cmd.add_option("CONTAINER", ID, "Container ID")->required();
    cmd.add_option("COMMAND", command, "Command to execute");
    cmd.callback([this] {
        if (UNLIKELY(command.empty() && !process_file)) {
            throw CLI::ValidationError("At least one of COMMAND or --process must be provided");
        }

        if (UNLIKELY(!command.empty() && process_file)) {
            throw CLI::ValidationError("COMMAND and --process are mutually exclusive");
        }
    });
}

auto exec_command::execute(const execution_options &execution) && -> int
{
    status_directory_manager mgr(execution.root);
    runtime_t runtime(std::move(mgr));

    const auto &container_refs = runtime.containers();
    const auto container = container_refs.find(ID);
    if (UNLIKELY(container == container_refs.cend())) {
        throw std::runtime_error("container not found");
    }

    exec_container_option option;
    option.preserve_fds = preserve_fds;

    if (process_file) {
        option.proc = config::process::load(process_file.value());
    }

    option.cwd = std::move(cwd);
    if (tty) {
        option.tty = true;
    }

    if (no_new_privs) {
        option.no_new_privs = true;
    }

    option.extra_envs = std::move(envs);
    if (user) {
        option.uid = user->uid;
        option.gid = user->gid;
    }
    option.command = std::move(command);

    const auto needs_terminal = option.proc ? option.proc->terminal.value_or(false) : option.tty;
    if (needs_terminal && console_socket) {
        option.console_socket = infra::unix_socket::connect(*console_socket);
    }

    option.caps = std::move(caps);

    return container->second.exec(std::move(option));
}

} // namespace linyaps_box::command
