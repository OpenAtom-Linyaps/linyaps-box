// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "gtest_compat.h" // IWYU pragma: keep
#include "linyaps_box/infra/event_loop.h"
#include "linyaps_box/os/io.h"
#include "linyaps_box/os/net.h"
#include "linyaps_box/os/pipe.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include <sys/socket.h>

namespace {

using namespace linyaps_box::infra;
namespace os = linyaps_box::os;
using Loop = event_loop;
using Fd = os::file_descriptor;

auto pipe_pair() -> std::array<Fd, 2>
{
    auto [reader, writer] =
      os::throw_if_error(os::pipe2(os::sys::pipe_flags::cloexec | os::sys::pipe_flags::nonblock),
                         "create test pipe");
    return { std::move(reader), std::move(writer) };
}

auto socket_pair() -> std::array<Fd, 2>
{
    auto [first, second] = os::throw_if_error(
      os::socketpair(os::sys::address_family::unix,
                     os::sys::socket_type::stream,
                     os::sys::socket_flag::cloexec | os::sys::socket_flag::nonblock),
      "create test socket pair");
    return { std::move(first), std::move(second) };
}

auto send_byte(os::file_descriptor_ref fd) -> void
{
    const std::array payload{ std::byte{ 'x' } };
    if (os::throw_if_error(os::write(fd, payload), "write test byte") != payload.size()) {
        throw std::runtime_error("incomplete test byte write");
    }
}

auto read_byte(os::file_descriptor_ref fd) -> void
{
    std::array<std::byte, 1> payload{ };
    const auto count = os::throw_if_error(os::read(fd, payload), "read test byte");
    if (count != payload.size() || payload[0] != std::byte{ 'x' }) {
        throw std::runtime_error("expected one unchanged test byte");
    }
}

template <typename Predicate>
auto run_until(Loop &loop, Predicate &&done) -> void
{
    if (loop.run_until(std::forward<Predicate>(done),
                       Loop::clock::now() + std::chrono::seconds{ 1 })
        != Loop::wait_result::completed) {
        throw std::runtime_error("event loop test timed out");
    }
}

struct handler
{
    unsigned calls{ 0 };
    std::function<void(io_event)> action;
    watcher watch;

    handler() = default;
    handler(const handler &) = delete;
    auto operator=(const handler &) -> handler & = delete;
    handler(handler &&) = delete;
    auto operator=(handler &&) -> handler & = delete;

    auto on_event(io_event event) noexcept -> void
    {
        ++calls;
        if (action) {
            action(event);
        }
    }

    auto bind(Loop &loop,
              os::file_descriptor_ref fd,
              io_interests interest = { },
              Loop::priority priority = Loop::priority::normal) -> void
    {
        watch = os::throw_if_error(loop.watch<&handler::on_event>(fd, interest, *this, priority));
    }
};

TEST(EventLoop, DispatchesToExistingNonMovableTarget)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [](io_event event) {
        EXPECT_TRUE(event.ready.contains(io_ready::read));
        EXPECT_FALSE(event.scheduled);
        read_byte(event.fd);
    };
    target.bind(loop, pipe[0], io_interest::read);

    send_byte(pipe[1]);
    run_until(loop, [&] {
        return target.calls == 1;
    });

    send_byte(pipe[1]);
    run_until(loop, [&] {
        return target.calls == 2;
    });
}

TEST(EventLoop, AcceptsConstReferenceCallback)
{
    struct receiver
    {
        unsigned calls{ 0 };

        auto on_event(const io_event &event) noexcept -> void
        {
            ++calls;
            EXPECT_TRUE(event.ready.contains(io_ready::read));
            EXPECT_FALSE(event.scheduled);
            read_byte(event.fd);
        }
    };

    auto pipe = pipe_pair();
    Loop loop;
    receiver target;
    auto watch =
      os::throw_if_error(loop.watch<&receiver::on_event>(pipe[0], io_interest::read, target));

    send_byte(pipe[1]);
    run_until(loop, [&] {
        return target.calls == 1;
    });
}

TEST(EventLoop, DispatchesWritableReadiness)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [&](io_event event) {
        EXPECT_TRUE(event.ready.contains(io_ready::write));
        EXPECT_FALSE(event.ready.contains(io_ready::read));
        EXPECT_FALSE(event.scheduled);
        EXPECT_TRUE(target.watch.cancel());
    };
    target.bind(loop, pipe[1], io_interest::write);

    run_until(loop, [&] {
        return target.calls != 0;
    });
    EXPECT_EQ(target.calls, 1U);
}

TEST(EventLoop, ReportsHangupAndAllowsBufferedDataToDrain)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [&](io_event event) {
        EXPECT_TRUE(event.ready.contains(io_ready::hangup));
        EXPECT_TRUE(event.ready.contains(io_ready::read));
        read_byte(event.fd);
        std::array<std::byte, 1> payload{ };
        EXPECT_EQ(os::throw_if_error(os::read(event.fd, payload), "read EOF"), 0U);
        EXPECT_TRUE(target.watch.cancel());
    };

    target.bind(loop, pipe[0], io_interest::read);
    send_byte(pipe[1]);
    os::throw_if_error(os::close(std::move(pipe[1])));

    run_until(loop, [&] {
        return target.calls != 0;
    });
    EXPECT_EQ(target.calls, 1U);
}

TEST(EventLoop, ReportsPeerWriteShutdown)
{
    auto sockets = socket_pair();
    Loop loop;
    handler target;
    target.action = [&](io_event event) {
        EXPECT_TRUE(event.ready.contains(io_ready::peer_shutdown));
        std::array<std::byte, 1> payload{ };
        EXPECT_EQ(os::throw_if_error(os::read(event.fd, payload), "read EOF"), 0U);
        EXPECT_TRUE(target.watch.cancel());
    };

    target.bind(loop, sockets[0], io_interest::peer_shutdown);
    ASSERT_EQ(::shutdown(sockets[1].get(), SHUT_WR), 0);

    run_until(loop, [&] {
        return target.calls != 0;
    });

    EXPECT_EQ(target.calls, 1U);
    send_byte(sockets[0]);
    read_byte(sockets[1]);
}

TEST(EventLoop, ReplacesReadAndWriteInterestsOnActiveRegistration)
{
    auto sockets = socket_pair();
    Loop loop;
    handler target;
    target.action = [&](io_event event) {
        EXPECT_TRUE(event.ready.contains(io_ready::write));
        EXPECT_FALSE(event.ready.contains(io_ready::read));
        EXPECT_TRUE(target.watch.update(io_interest::read));
    };

    target.bind(loop, sockets[0], io_interest::read);
    EXPECT_TRUE(target.watch.update(io_interest::write));

    run_until(loop, [&] {
        return target.calls != 0;
    });

    EXPECT_EQ(target.calls, 1U);
    target.action = [](io_event event) {
        EXPECT_TRUE(event.ready.contains(io_ready::read));
        EXPECT_FALSE(event.ready.contains(io_ready::write));
        read_byte(event.fd);
    };

    send_byte(sockets[1]);
    run_until(loop, [&] {
        return target.calls >= 2;
    });
    EXPECT_EQ(target.calls, 2U);
}

TEST(EventLoop, CancellationLeavesBusinessStateOwnedByCaller)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [&](io_event) {
        EXPECT_TRUE(target.watch.cancel());
        EXPECT_FALSE(target.watch.active());
        EXPECT_EQ(target.calls, 1U);
    };

    target.bind(loop, pipe[0]);
    target.watch.schedule();

    run_until(loop, [&] {
        return !target.watch.active();
    });
    EXPECT_EQ(target.calls, 1U);
}

TEST(EventLoop, CoalescesContinuationRequestsWithoutInlineDispatch)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [&](io_event event) {
        EXPECT_TRUE(event.scheduled);
        EXPECT_TRUE(event.ready.empty());
        if (target.calls == 1) {
            target.watch.schedule();
            target.watch.schedule();
            EXPECT_EQ(target.calls, 1U);
        }
    };

    target.bind(loop, pipe[0]);
    target.watch.schedule();
    target.watch.schedule();
    EXPECT_EQ(target.calls, 0U);

    run_until(loop, [&] {
        return target.calls >= 2;
    });
    EXPECT_EQ(target.calls, 2U);
}

TEST(EventLoop, CoalescesReadinessAndContinuation)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [](io_event event) {
        EXPECT_TRUE(event.scheduled);
        EXPECT_TRUE(event.ready.contains(io_ready::read));
        read_byte(event.fd);
    };

    target.bind(loop, pipe[0], io_interest::read);
    target.watch.schedule();
    send_byte(pipe[1]);

    run_until(loop, [&] {
        return target.calls != 0;
    });
    EXPECT_EQ(target.calls, 1U);
}

TEST(EventLoop, RegistrationGrowthAndSelfCancellationKeepTargetStable)
{
    auto pipe = pipe_pair();
    std::vector<std::array<Fd, 2>> other_pipes;
    other_pipes.reserve(32);
    for (std::size_t i = 0; i < 32; ++i) {
        other_pipes.push_back(pipe_pair());
    }

    Loop loop;
    std::array<handler, 32> others;
    handler target;
    target.action = [&](io_event) {
        for (std::size_t i = 0; i < others.size(); ++i) {
            others[i].bind(loop, other_pipes[i][0]);
            others[i].watch.schedule();
        }
        EXPECT_TRUE(target.watch.cancel());
        EXPECT_EQ(target.calls, 1U);
    };

    target.bind(loop, pipe[0]);
    target.watch.schedule();

    run_until(loop, [&] {
        return !target.watch.active()
          && std::all_of(others.begin(), others.end(), [](const handler &other) {
                 return other.calls != 0;
             });
    });

    for (std::size_t i = 0; i < others.size(); ++i) {
        SCOPED_TRACE(i);
        EXPECT_TRUE(others[i].watch.active());
        EXPECT_EQ(others[i].calls, 1U);
    }
}

TEST(EventLoop, InterestUpdatesCanReplaceQueuedReadinessWithContinuation)
{
    auto first_pipe = pipe_pair();
    auto second_pipe = pipe_pair();
    Loop loop;
    handler normal;
    handler high;

    normal.action = [](io_event event) {
        EXPECT_TRUE(event.scheduled);
        EXPECT_TRUE(event.ready.empty());
        read_byte(event.fd);
    };

    normal.bind(loop, second_pipe[0], io_interest::read);
    high.action = [&](io_event) {
        EXPECT_TRUE(normal.watch.update({ }));
        normal.watch.schedule();
        normal.watch.schedule();
    };

    high.bind(loop, first_pipe[0], { }, Loop::priority::high);
    high.watch.schedule();
    send_byte(second_pipe[1]);

    run_until(loop, [&] {
        return normal.calls != 0;
    });
    EXPECT_EQ(normal.calls, 1U);
}

TEST(EventLoop, CancelsQueuedWatcherBeforeItRuns)
{
    auto first_pipe = pipe_pair();
    auto second_pipe = pipe_pair();
    Loop loop;
    handler first;
    handler second;
    first.action = [&](io_event) {
        EXPECT_TRUE(second.watch.cancel());
    };
    second.action = [&](io_event) {
        EXPECT_TRUE(first.watch.cancel());
    };

    first.bind(loop, first_pipe[0]);
    second.bind(loop, second_pipe[0]);
    first.watch.schedule();
    second.watch.schedule();

    run_until(loop, [&] {
        return first.calls + second.calls != 0;
    });
    EXPECT_EQ(first.calls + second.calls, 1U);
    EXPECT_EQ(first.watch.active(), first.calls != 0);
    EXPECT_EQ(second.watch.active(), second.calls != 0);
}

TEST(EventLoop, DestroyingAnotherOwnerCancelsItsQueuedCallback)
{
    auto first_pipe = pipe_pair();
    auto second_pipe = pipe_pair();
    Loop loop;
    std::optional<handler> first{ std::in_place };
    std::optional<handler> second{ std::in_place };
    unsigned calls = 0;
    first->action = [&](io_event) {
        ++calls;
        second.reset();
    };
    second->action = [&](io_event) {
        ++calls;
        first.reset();
    };

    first->bind(loop, first_pipe[0]);
    second->bind(loop, second_pipe[0]);
    first->watch.schedule();
    second->watch.schedule();

    run_until(loop, [&] {
        return calls != 0;
    });

    EXPECT_EQ(calls, 1U);
    EXPECT_NE(first.has_value(), second.has_value());
}

TEST(EventLoop, SelfCancellationCanReregisterSameFd)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler first;
    handler replacement;
    first.action = [&](io_event event) {
        EXPECT_TRUE(first.watch.cancel());
        replacement.bind(loop, event.fd, io_interest::read);
    };

    replacement.action = [](io_event event) {
        read_byte(event.fd);
    };

    first.bind(loop, pipe[0], io_interest::read);
    send_byte(pipe[1]);

    run_until(loop, [&] {
        return replacement.calls != 0;
    });

    EXPECT_EQ(first.calls, 1U);
    EXPECT_FALSE(first.watch.active());
    EXPECT_TRUE(replacement.watch.active());
}

TEST(EventLoop, ThrowingCallbackTerminates)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [](io_event) {
        throw std::runtime_error("callback failed");
    };

    target.bind(loop, pipe[0]);
    target.watch.schedule();

    EXPECT_DEATH(run_until(loop,
                           [] {
                               return false;
                           }),
                 "");
}

TEST(EventLoop, WatchReportsKernelErrorInsteadOfThrowing)
{
    Loop loop;
    handler target;
    const auto result = loop.watch<&handler::on_event>(
      os::file_descriptor_ref::borrow(std::numeric_limits<int>::max()),
      io_interest::read,
      target);

    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), std::errc::bad_file_descriptor);
    EXPECT_FALSE(target.watch.active());
}

TEST(EventLoop, ReportsStalledWhenNoSourceCanMakeProgress)
{
    Loop loop;
    const auto never = [] {
        return false;
    };
    EXPECT_EQ(loop.run_until(never), Loop::wait_result::stalled);
    const auto always = [] {
        return true;
    };
    EXPECT_EQ(loop.run_until(always), Loop::wait_result::completed);
}

TEST(EventLoop, UpdateAfterCloseKeepsLoopUsable)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.bind(loop, pipe[0], io_interest::read);

    os::throw_if_error(os::close(std::move(pipe[0])));

    // The kernel registration is already gone, the desired state is reached.
    EXPECT_FALSE(target.watch.update({ }));
    EXPECT_TRUE(target.watch.active());

    // The failed DEL must not poison the loop.
    target.watch.schedule();
    run_until(loop, [&] {
        return target.calls != 0;
    });

    EXPECT_EQ(target.calls, 1U);
    EXPECT_TRUE(target.watch.cancel());
    EXPECT_FALSE(target.watch.active());
}

TEST(EventLoop, SchedulesContinuationAcrossPrioritiesWithoutInlineDispatch)
{
    auto first_pipe = pipe_pair();
    auto second_pipe = pipe_pair();
    Loop loop;
    handler normal;
    handler high;
    normal.bind(loop, second_pipe[0]);
    high.action = [&](io_event) {
        normal.watch.schedule();
        EXPECT_EQ(normal.calls, 0U);
    };

    high.bind(loop, first_pipe[0], { }, Loop::priority::high);
    high.watch.schedule();

    run_until(loop, [&] {
        return normal.calls != 0;
    });
    EXPECT_EQ(high.calls, 1U);
    EXPECT_EQ(normal.calls, 1U);
}

TEST(EventLoop, SelfScheduledHighPriorityDoesNotStarveNormalPriority)
{
    auto first_pipe = pipe_pair();
    auto second_pipe = pipe_pair();
    Loop loop;
    handler normal;
    handler high;
    high.action = [&](io_event) {
        high.watch.schedule();
    };

    high.bind(loop, first_pipe[0], { }, Loop::priority::high);
    normal.bind(loop, second_pipe[0]);
    high.watch.schedule();
    normal.watch.schedule();

    run_until(loop, [&] {
        return normal.calls != 0;
    });

    EXPECT_EQ(normal.calls, 1U);
    EXPECT_GT(high.calls, 0U);
}

TEST(EventLoop, PausesAndResumesReadiness)
{
    auto pipe = pipe_pair();
    auto sentinel_pipe = pipe_pair();
    Loop loop;
    handler target;
    handler sentinel;
    target.action = [](io_event event) {
        read_byte(event.fd);
    };

    target.bind(loop, pipe[0], io_interest::read);
    EXPECT_TRUE(target.watch.update({ }));
    send_byte(pipe[1]);
    sentinel.bind(loop, sentinel_pipe[0], { }, Loop::priority::high);
    sentinel.watch.schedule();
    run_until(loop, [&] {
        return sentinel.calls != 0;
    });

    EXPECT_EQ(target.calls, 0U);
    EXPECT_TRUE(target.watch.update(io_interest::read));

    run_until(loop, [&] {
        return target.calls != 0;
    });
    EXPECT_EQ(target.calls, 1U);
}

TEST(EventLoop, RecreatingOwnerDoesNotDispatchStaleWork)
{
    auto pipe = pipe_pair();
    Loop loop;
    std::optional<handler> target;
    bool stale_called = false;
    target.emplace();
    target->action = [&](io_event) {
        stale_called = true;
    };

    target->bind(loop, pipe[0]);
    target->watch.schedule();
    target.reset();
    target.emplace();
    target->bind(loop, pipe[0]);
    target->watch.schedule();

    run_until(loop, [&] {
        return target->calls != 0;
    });
    EXPECT_FALSE(stale_called);
    EXPECT_EQ(target->calls, 1U);
}

TEST(EventLoop, WatcherMovesPreserveTargetBinding)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.bind(loop, pipe[0]);
    auto watch = std::move(target.watch);
    EXPECT_FALSE(target.watch.active());
    watch.schedule();
    run_until(loop, [&] {
        return target.calls == 1;
    });

    target.watch = std::move(watch);
    EXPECT_FALSE(watch.active());
    target.watch.schedule();
    run_until(loop, [&] {
        return target.calls == 2;
    });
}

TEST(EventLoop, OneTargetHandlesMultipleRegistrations)
{
    auto first_pipe = pipe_pair();
    auto second_pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [](io_event event) {
        read_byte(event.fd);
    };

    const auto first =
      os::throw_if_error(loop.watch<&handler::on_event>(first_pipe[0], io_interest::read, target));
    const auto second =
      os::throw_if_error(loop.watch<&handler::on_event>(second_pipe[0], io_interest::read, target));
    send_byte(first_pipe[1]);
    send_byte(second_pipe[1]);

    run_until(loop, [&] {
        return target.calls == 2;
    });
}

TEST(EventLoop, MovableTargetTypeCanBeUsedWithoutMovingIt)
{
    struct counter
    {
        unsigned calls{ 0 };

        auto on_event([[maybe_unused]] io_event ev) noexcept -> void { ++calls; }
    };

    static_assert(std::is_move_constructible_v<counter>);
    auto pipe = pipe_pair();
    Loop loop;
    counter target;
    auto watch = os::throw_if_error(loop.watch<&counter::on_event>(pipe[0], { }, target));
    watch.schedule();

    run_until(loop, [&] {
        return target.calls == 1;
    });
}

TEST(EventLoop, RejectsRecursiveDriving)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.action = [&](io_event) {
        EXPECT_THROW(loop.run_until([] {
            return true;
        }),
                     std::logic_error);
    };

    target.bind(loop, pipe[0]);
    target.watch.schedule();

    run_until(loop, [&] {
        return target.calls != 0;
    });
}

TEST(EventLoop, PredicateExceptionLeavesLoopUsable)
{
    Loop loop;
    EXPECT_THROW(loop.run_until([]() -> bool {
        throw std::runtime_error("condition failed");
    }),
                 std::runtime_error);

    EXPECT_NO_THROW(loop.run_until([] {
        return true;
    }));
}

TEST(EventLoop, BorrowsMoveOnlyPredicateDuringDriving)
{
    auto pipe = pipe_pair();
    Loop loop;
    handler target;
    target.bind(loop, pipe[0]);
    auto done = [owned = std::make_unique<int>(42), &target] {
        return *owned == 42 && target.calls != 0;
    };
    target.watch.schedule();

    run_until(loop, done);
    EXPECT_TRUE(done());
}

TEST(EventLoop, CompletedPredicateTakesPrecedenceOverExpiredDeadline)
{
    Loop loop;
    const std::optional<Loop::clock::time_point> deadline = Loop::clock::now();
    const auto completed = [] {
        return true;
    };
    EXPECT_EQ(loop.run_until(completed, deadline), Loop::wait_result::completed);

    const auto timedOut = [] {
        return false;
    };
    EXPECT_EQ(loop.run_until(timedOut, deadline), Loop::wait_result::timed_out);
}

TEST(EventLoop, AcceptsFunctionConditionsAndRejectsNull)
{
    Loop loop;
    auto done = +[] {
        return true;
    };

    EXPECT_EQ(loop.run_until(done), Loop::wait_result::completed);
    EXPECT_NO_THROW(loop.run_until(*done));
    done = nullptr;
    EXPECT_THROW(loop.run_until(done), std::logic_error);
    EXPECT_THROW(loop.run_until(done, Loop::clock::now()), std::logic_error);
}

TEST(EventLoop, RepeatedContinuationsAllowEveryWatcherToMakeProgress)
{
    constexpr std::size_t count = 64;
    constexpr unsigned rounds = 64;
    std::vector<std::array<Fd, 2>> pipes;
    pipes.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        pipes.push_back(pipe_pair());
    }

    Loop loop;
    std::array<handler, count> targets;
    for (std::size_t i = 0; i < count; ++i) {
        targets[i].action = [&, i](io_event) {
            targets[i].watch.schedule();
        };
        targets[i].bind(loop, pipes[i][0]);
        targets[i].watch.schedule();
    }

    run_until(loop, [&] {
        return std::all_of(targets.begin(), targets.end(), [](const handler &target) {
            return target.calls >= rounds;
        });
    });
}

} // namespace
