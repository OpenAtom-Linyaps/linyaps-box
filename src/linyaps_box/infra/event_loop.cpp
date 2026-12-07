// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "linyaps_box/infra/event_loop.h"

#include "linyaps_box/log/macro.h"
#include "linyaps_box/os/event.h"
#include "linyaps_box/utils/defer.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <exception>
#include <limits>
#include <tuple>
#include <utility>

namespace linyaps_box::infra {

namespace {
constexpr std::size_t high_service_class = 0;
constexpr std::size_t normal_service_class = 1;
constexpr std::size_t high_pri_quota = 16;
constexpr std::size_t normal_pri_quota = 4;
constexpr std::size_t kernel_batch_capacity = 64;
constexpr auto npos = std::numeric_limits<std::size_t>::max();

auto service_class(event_loop::priority value) noexcept -> std::size_t
{
    return value == event_loop::priority::high ? high_service_class : normal_service_class;
}

auto validate_interest(io_interests interest) -> void
{
    if (UNLIKELY(!io_interests::all().contains(interest))) {
        throw std::logic_error("invalid event loop interest");
    }
}

template <typename T>
auto reserve_for(std::vector<T> &values, std::size_t needed) -> void
{
    if (values.capacity() < needed) {
        values.reserve(std::max(needed, values.capacity() * 2));
    }
}

using kernel_interest = utils::bitflags<os::sys::epoll_event_flag>;

auto to_kernel(io_interests interest) noexcept -> kernel_interest
{
    using flag = os::sys::epoll_event_flag;
    kernel_interest result;

    result.set(flag::in, interest.contains(io_interest::read));
    result.set(flag::out, interest.contains(io_interest::write));
    result.set(flag::rdhup, interest.contains(io_interest::peer_shutdown));
    return result;
}

auto from_kernel(std::uint32_t native, io_interests interest) noexcept -> io_readiness
{
    using flag = os::sys::epoll_event_flag;
    const auto events = kernel_interest::from_raw_truncate(native);
    io_readiness result;
    result.set(io_ready::read, events.contains(flag::in) && interest.contains(io_interest::read));
    result.set(io_ready::write,
               events.contains(flag::out) && interest.contains(io_interest::write));
    result.set(io_ready::peer_shutdown,
               events.contains(flag::rdhup) && interest.contains(io_interest::peer_shutdown));
    result.set(io_ready::error, events.contains(flag::err));
    result.set(io_ready::hangup, events.contains(flag::hup));
    return result;
}

auto retain_interest(io_readiness ready, io_interests interest) noexcept -> io_readiness
{
    if (interest.empty()) {
        return { };
    }

    if (!interest.contains(io_interest::read)) {
        ready.unset(io_ready::read);
    }

    if (!interest.contains(io_interest::write)) {
        ready.unset(io_ready::write);
    }

    if (!interest.contains(io_interest::peer_shutdown)) {
        ready.unset(io_ready::peer_shutdown);
    }

    return ready;
}
} // namespace

struct event_loop::entry
{
    struct callback
    {
        void *object;
        void (*invoke)(void *, io_event) noexcept;
    };

    auto enqueue(pending_queue &queue) -> void
    {
        if (pending_index != npos) {
            return;
        }

        pending_index = queue.push(id);
    }

    auto unqueue(pending_queue &queue) noexcept -> void
    {
        if (pending_index != npos) {
            queue.erase(pending_index);
            pending_index = npos;
        }
    }

    callback handler;
    std::uint64_t id;
    std::size_t pending_index{ npos };
    os::file_descriptor_ref fd;
    io_interests interest;
    io_readiness pending;
    event_loop::priority priority;
    bool scheduled{ false };
};

watcher::watcher(event_loop &loop, std::uint64_t id) noexcept
    : loop(&loop)
    , id(id)
{
    ++this->loop->watcher_owners_;
}

watcher::~watcher() noexcept
{
    std::ignore = cancel_impl();
}

watcher::watcher(watcher &&other) noexcept
    : loop(std::exchange(other.loop, nullptr))
    , id(std::exchange(other.id, 0))
{
}

auto watcher::operator=(watcher &&other) noexcept -> watcher &
{
    if (this != &other) {
        std::ignore = cancel_impl();

        loop = std::exchange(other.loop, nullptr);
        id = std::exchange(other.id, 0);
    }

    return *this;
}

auto watcher::active() const noexcept -> bool
{
    return loop != nullptr && loop->find(id) != nullptr;
}

auto watcher::update(io_interests interest) -> os::Result<void>
{
    if (UNLIKELY(loop == nullptr)) {
        throw std::logic_error("empty watcher");
    }

    return loop->update(id, interest);
}

auto watcher::schedule() -> void
{
    if (UNLIKELY(loop == nullptr)) {
        throw std::logic_error("empty watcher");
    }

    loop->schedule(id);
}

auto watcher::cancel() -> os::Result<void>
{
    if (const auto error = cancel_impl(); UNLIKELY(!!error)) {
        return os::unexpected{ error };
    }

    return { };
}

auto watcher::cancel_impl() noexcept -> std::error_code
{
    if (loop == nullptr) {
        return { };
    }

    auto *tmp_loop = std::exchange(loop, nullptr);
    auto const result = tmp_loop->cancel(std::exchange(id, 0));
    --tmp_loop->watcher_owners_;
    return result;
}

event_loop::event_loop()
    : poll_(os::throw_if_error(os::epoll_create(os::sys::epoll_create_flag::cloexec),
                               "failed to create event loop"))
{
}

event_loop::~event_loop() noexcept
{
    if (UNLIKELY(running_)) {
        LINYAPS_BOX_LOG_FATAL("event_loop lifetime violation: recursive drive");
        std::terminate();
    }

    if (UNLIKELY(watcher_owners_ != 0)) {
        LINYAPS_BOX_LOG_FATAL("event_loop lifetime violation: {} watcher handles not released",
                              watcher_owners_);
        std::terminate();
    }
}

auto event_loop::find(std::uint64_t id) noexcept -> entry *
{
    const auto it = std::lower_bound(entries_.begin(),
                                     entries_.end(),
                                     id,
                                     [](const auto &record, std::uint64_t value) {
                                         return record.id < value;
                                     });

    return it == entries_.end() || it->id != id ? nullptr : &*it;
}

auto event_loop::require(std::uint64_t id) -> entry &
{
    auto *record = find(id);
    if (UNLIKELY(record == nullptr)) {
        throw std::logic_error(fmt::format("event_loop: stopped watcher: id={}", id));
    }

    return *record;
}

auto event_loop::add(os::file_descriptor_ref fd,
                     io_interests interest,
                     void *object,
                     void (*invoke)(void *, io_event) noexcept,
                     priority value) -> os::Result<watcher>
{
    validate_interest(interest);

    if (UNLIKELY(value != priority::high && value != priority::normal)) {
        throw std::logic_error("invalid event loop priority");
    }

    if (UNLIKELY(next_id_ == 0)) {
        throw std::logic_error("event_loop registration id exhausted");
    }

    std::array<std::size_t, 2> counts{ };
    for (const auto &record : entries_) {
        if (UNLIKELY(record.fd == fd)) {
            throw std::logic_error(fmt::format("event_loop: fd is already watched: {}", fd.get()));
        }

        ++counts[service_class(record.priority)];
    }

    ++counts[service_class(value)];

    reserve_for(entries_, entries_.size() + 1);

    for (std::size_t cls = 0; cls < pending_.size(); ++cls) {
        pending_[cls].reserve_for(counts[cls]);
    }

    const auto id = next_id_++;
    assert(entries_.empty() || entries_.back().id < id);
    if (!interest.empty()) {
        const auto added = os::epoll_add(poll_, fd, id, to_kernel(interest));
        if (!added) {
            return os::unexpected{ added.error() };
        }
    }

    entries_.push_back(
      { entry::callback{ object, invoke }, id, npos, fd, interest, { }, value, false });

    if (!interest.empty()) {
        ++installed_;
    }

    return watcher{ *this, id };
}

auto event_loop::update(std::uint64_t id, io_interests interest) -> os::Result<void>
{
    validate_interest(interest);
    auto &record = require(id);
    if (interest == record.interest) {
        return { };
    }

    const auto fd = record.fd;
    std::error_code error;
    if (interest.empty()) {
        const auto removed = os::epoll_delete(poll_, fd);
        if (!removed) {
            error = removed.error();
        }

        --installed_;
    } else if (record.interest.empty()) {
        const auto added = os::epoll_add(poll_, fd, id, to_kernel(interest));
        if (!added) {
            return os::unexpected{ added.error() };
        }
        ++installed_;
    } else {
        const auto modified = os::epoll_modify(poll_, fd, id, to_kernel(interest));
        if (!modified) {
            return os::unexpected{ modified.error() };
        }
    }

    record.interest = interest;
    record.pending = retain_interest(record.pending, interest);
    const auto cls = service_class(record.priority);
    if (!record.scheduled && record.pending.empty()) {
        record.unqueue(pending_[cls]);
    }

    if (UNLIKELY(!!error)) {
        return os::unexpected{ error };
    }

    return { };
}

auto event_loop::schedule(std::uint64_t id) -> void
{
    auto &record = require(id);
    record.scheduled = true;
    const auto cls = service_class(record.priority);
    record.enqueue(pending_[cls]);
}

auto event_loop::cancel(std::uint64_t id) noexcept -> std::error_code
{
    auto *record = find(id);
    if (record == nullptr) {
        return { };
    }

    std::error_code error;
    if (!record->interest.empty()) {
        const auto removed = os::epoll_delete(poll_, record->fd);
        if (!removed) {
            // The registration is already gone, still retire the entry.
            error = removed.error();
        }

        --installed_;
    }

    const auto cls = service_class(record->priority);
    record->unqueue(pending_[cls]);

    // dispatch copies the callback, so erasing here cannot invalidate a running one.
    const auto index = record - entries_.data();
    entries_.erase(entries_.begin() + index);

    return error;
}

auto event_loop::drive(void *condition,
                       bool (*done)(void *),
                       std::optional<clock::time_point> deadline) -> wait_result
{
    if (UNLIKELY(running_)) {
        throw std::logic_error("recursive event loop driving");
    }

    running_ = true;
    const auto guard = utils::make_defer([this]() noexcept {
        running_ = false;
    });

    while (true) {
        if (done(condition)) {
            return wait_result::completed;
        }

        if (deadline && clock::now() >= *deadline) {
            return wait_result::timed_out;
        }

        if (UNLIKELY(!turn_once(deadline))) {
            return wait_result::stalled;
        }
    }
}

auto event_loop::turn_once(std::optional<clock::time_point> deadline) -> bool
{
    for (auto &queue : pending_) {
        queue.compact([this](std::uint64_t id, std::size_t index) {
            require(id).pending_index = index;
        });
    }

    const bool runnable =
      !pending_[high_service_class].empty() || !pending_[normal_service_class].empty();
    if (!runnable && installed_ == 0 && !deadline) {
        return false;
    }

    std::optional<std::chrono::milliseconds> timeout;
    if (runnable) {
        timeout = std::chrono::milliseconds{ 0 };
    } else if (deadline) {
        const auto now = clock::now();
        timeout = *deadline <= now ? std::chrono::milliseconds{ 0 }
                                   : std::chrono::ceil<std::chrono::milliseconds>(*deadline - now);
    }

    std::array<epoll_event, kernel_batch_capacity> raw; // NOLINT
    const auto ready = os::epoll_wait(poll_, raw, timeout);
    if (UNLIKELY(!ready && ready.error() != std::errc::interrupted)) {
        throw std::system_error(ready.error(), "wait for event loop");
    }

    if (ready) {
        for (std::size_t i = 0; i < *ready; ++i) {
            auto &record = require(raw[i].data.u64);
            record.pending |= from_kernel(raw[i].events, record.interest);

            if (!record.pending.empty()) {
                const auto cls = service_class(record.priority);
                record.enqueue(pending_[cls]);
            }
        }
    }

    // Freeze both ranges before callbacks can schedule more.
    const auto high_limit = pending_[high_service_class].size();
    const auto normal_limit = pending_[normal_service_class].size();

    const auto dispatch_queue =
      [this](pending_queue &queue, std::size_t limit, std::size_t budget) {
          std::size_t called{ 0 };
          for (std::size_t i = 0; i < limit && called < budget; ++i) {
              const auto id = queue.take(i);
              if (id == 0) {
                  continue;
              }

              // Snapshot before invoking, the callback may erase this entry.
              const auto prepared = [&] {
                  auto &record = require(id);
                  record.pending_index = npos;
                  const auto ready = std::exchange(record.pending, { });
                  const auto scheduled = std::exchange(record.scheduled, false);
                  return std::tuple{ io_event{ record.fd, ready, scheduled }, record.handler };
              }();

              const auto &event = std::get<0>(prepared);
              const auto &callable = std::get<1>(prepared);
              ++called;

              callable.invoke(callable.object, event);
          }
      };

    dispatch_queue(pending_[high_service_class], high_limit, high_pri_quota);
    dispatch_queue(pending_[normal_service_class], normal_limit, normal_pri_quota);

    return true;
}
} // namespace linyaps_box::infra
