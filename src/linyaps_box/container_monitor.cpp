// SPDX-FileCopyrightText: 2025 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/container_monitor.h"

#include "linyaps_box/log/macro.h"
#include "linyaps_box/os/fs.h"
#include "linyaps_box/os/io.h"
#include "linyaps_box/os/process.h"
#include "linyaps_box/os/signal.h"
#include "linyaps_box/os/termios.h"
#include "linyaps_box/utils/utils.h"

#include <fmt/std.h>
#include <sys/signalfd.h>

#include <algorithm>

#include <unistd.h>

namespace linyaps_box {
namespace {

// Detect a local terminal to mirror window-resize events from.
// Prefers stdin, then stdout; falls back to /dev/tty.
auto detect_host_tty() -> std::optional<os::file_descriptor>
{
    LINYAPS_BOX_LOG_DEBUG("detect host available tty");

    for (const auto io : { STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO }) {
        const auto fd = os::file_descriptor_ref::borrow(io);
        const auto ret = os::isatty(fd);
        if (UNLIKELY(!ret)) {
            continue;
        }

        return os::throw_if_error(os::fcntl_dupfd_cloexec(fd, 0));
    }

    auto tty_res =
      os::open("/dev/tty", { os::sys::open_flag::cloexec, os::sys::access_mode::read_only });
    if (!tty_res) {
        return std::nullopt;
    }

    auto tty = std::move(*tty_res);
    if (LIKELY(os::isatty(tty))) {
        return tty;
    }

    return std::nullopt;
}

// Dispatch EPOLLERR / EPOLLHUP on a forwarder's src/dst fds.
void handle_fd_error(const struct epoll_event &ev,
                     std::optional<io::Forwarder> &in_fwd,
                     std::optional<io::Forwarder> &out_fwd)
{
    if ((ev.events & (EPOLLERR | EPOLLHUP)) == 0) {
        return;
    }

    const auto mark = [fd = ev.data.fd](io::Forwarder &fwd) {
        if (fwd.src().get() == fd) {
            fwd.mark_src_eof();
        }
        if (fwd.dst().get() == fd) {
            fwd.mark_dst_failed();
        }
    };

    if (in_fwd) {
        mark(*in_fwd);
    }
    if (out_fwd) {
        mark(*out_fwd);
    }
}

} // anonymous namespace

auto container_monitor::enable_signal_forwarding() -> void
{
    const auto set = os::signal_set::full();
    os::throw_if_error(os::update_signal_mask(os::sys::signal_mask_operation::block, set),
                       "block signals for signalfd");
    signal_fd = os::throw_if_error(
      os::create_signalfd(set, os::sys::signalfd_flag::cloexec | os::sys::signalfd_flag::nonblock));

    // Reap any children that exited before signalfd was installed.
    // Without this they'd become zombies — signalfd only delivers SIGCHLD
    // for future events.
    while (true) {
        const auto result = linyaps_box::os::waitpid(-1, WNOHANG);
        if (!result || !*result) {
            break;
        }

        if ((*result)->pid == pid) {
            child_exited = true;
            exit_code = os::throw_if_error(os::get_exit_code((*result)->status));
        }
    }

    const auto signalfd_pollable = epoll.add(*signal_fd, EPOLLIN);
    if (!UNLIKELY(signalfd_pollable)) {
        throw std::runtime_error("failed to add signalfd to epoll");
    }
}

auto container_monitor::handle_signals() -> void
{
    while (true) {
        struct signalfd_siginfo info; // NOLINT
        auto result = os::read(*signal_fd, utils::as_writable_bytes(utils::span{ &info, 1 }));
        if (!result) {
            if (result.error() == std::errc::resource_unavailable_try_again) {
                break;
            }

            throw std::system_error(result.error(), "read signalfd");
        }

        assert(result.value() == sizeof(info));

        const auto signal =
          os::throw_if_error(os::signal_number::from_native(static_cast<int>(info.ssi_signo)));

        if (signal == os::signal_number::child) {
            const auto res = linyaps_box::os::waitpid(-1, WNOHANG);
            if (!res || !*res) {
                continue;
            }

            if ((*res)->pid == pid) {
                child_exited = true;
                exit_code = os::throw_if_error(os::get_exit_code((*res)->status));
            }

            continue;
        }

        if (signal == os::signal_number::winch) {
            if (master && tty) {
                master->resize(tty->window_size());
            }

            continue;
        }

        if (!child_exited) {
            static_cast<void>(os::kill_process(pid, signal));
        }
    }
}

auto container_monitor::kill_child() noexcept -> int
{
    const auto killed = os::kill_process(pid, os::signal_number::kill);
    if (!killed) {
        if (LIKELY(killed.error() == std::errc::no_such_process)) {
            return 0;
        }

        LINYAPS_BOX_LOG_ERROR_ERRNO(killed.error().value(), "failed to kill container");
        return -1;
    }

    const auto result = linyaps_box::os::waitpid(pid, 0);
    if (!result) {
        const auto &err = result.error();
        LINYAPS_BOX_LOG_ERROR("failed to wait container process: {}", err);
        return -1;
    }
    if (!*result) {
        LINYAPS_BOX_LOG_ERROR("wait container process returned no status");
        return -1;
    }

    return (*result)->pid;
}

auto container_monitor::enable_io_forwarding(terminal_master pty,
                                             os::file_descriptor_ref in,
                                             os::file_descriptor_ref out,
                                             bool mirror_host_size) -> void
{
    if (auto host = detect_host_tty(); host) {
        tty.emplace(std::move(*host)).enable_raw_mode();
    } else {
        tty.reset();
    }

    master = std::move(pty);

    // Mirror the host terminal size to the PTY master only when the OCI
    // config does not specify consoleSize; otherwise the child already
    // applied the configured size, and the host size must not override it.
    if (tty && master && mirror_host_size) {
        master->resize(tty->window_size());
    }

    // The PTY master fd is used bidirectionally: we write stdin into it AND
    // read its output back to stdout.  epoll needs two independent fd
    // registrations, so we duplicate the master fd here.
    os::throw_if_error(os::set_nonblock(master->fd_ref(), true));
    master_out = os::throw_if_error(os::fcntl_dupfd_cloexec(master->fd_ref(), 0));

    // Linux TTY buffer is hardcoded to 4K (N_TTY_BUF_SIZE). Using an 8K buffer
    // allows draining it in one shot and avoiding a redundant read() returning EAGAIN.
    constexpr auto buffer_size{ 8 * 1024 };
    if (!child_exited) {
        in_fwd.emplace(epoll, buffer_size);
        in_fwd->set_src(in);
        in_fwd->set_dst(master->fd_ref());
    }

    out_fwd.emplace(epoll, buffer_size);
    out_fwd->set_src(master_out.value());
    out_fwd->set_dst(out);

    // Prime the IO loop — drain any data already buffered.
    const auto drive_and_cleanup = [](std::optional<io::Forwarder> &fwd) {
        if (!fwd) {
            return;
        }

        fwd->drive();
        if (fwd->is_finished()) {
            fwd.reset();
        }
    };

    drive_and_cleanup(in_fwd);
    drive_and_cleanup(out_fwd);
}

auto container_monitor::wait_container_exit() -> int
{
    // After IO forwarding is set up, there may already be data in flight.
    // Spin once with timeout=0 to drain it without blocking.
    bool need_immediate_spin{ true };

    while (!child_exited || out_fwd) {
        const auto timeout = need_immediate_spin ? 0 : -1;
        const auto events = epoll.wait(timeout);

        // Handle signals before data forwarding to keep latency low.
        const auto *triggered_signal = std::find_if(events.cbegin(),
                                                    events.cend(),
                                                    [signal_fd = signal_fd->get()](const auto &e) {
                                                        return e.data.fd == signal_fd;
                                                    });

        if (triggered_signal != events.cend()) {
            handle_signals();

            // Once the child has exited, the PTY will shut down soon.
            // Mark the forwarders so the event loop can drain remaining
            // output and then terminate.
            if (child_exited) {
                if (in_fwd) {
                    in_fwd->mark_dst_failed();
                }
                if (out_fwd) {
                    out_fwd->mark_src_eof();
                }
            }
        }

        for (const auto &ev : events) {
            if (ev.data.fd == signal_fd->get()) {
                continue;
            }
            handle_fd_error(ev, in_fwd, out_fwd);
        }

        bool in_work{ false };
        bool out_work{ false };

        if (in_fwd) {
            in_work = in_fwd->drive();
        }
        if (out_fwd) {
            out_work = out_fwd->drive();
        }

        need_immediate_spin = in_work || out_work;

        // Release finished forwarders so the loop exit condition can
        // eventually be satisfied.
        if (in_fwd && in_fwd->is_finished()) {
            in_fwd.reset();
        }
        if (out_fwd && out_fwd->is_finished()) {
            out_fwd.reset();
        }
    }

    return exit_code;
}

} // namespace linyaps_box
