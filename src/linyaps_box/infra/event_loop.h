// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/os/file_describer.h"
#include "linyaps_box/os/result.h"
#include "linyaps_box/utils/enum_traits.h"
#include "linyaps_box/utils/utils.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace linyaps_box::infra {

enum class io_interest : std::uint8_t {
    read = 1U << 0U,
    write = 1U << 1U,
    peer_shutdown = 1U << 2U,
};
LINYAPS_ENABLE_BITMASK_ENUM(io_interest);
LINYAPS_REGISTER_ENUM_TABLE(io_interest,
                            3,
                            { io_interest::read, "read" },
                            { io_interest::write, "write" },
                            { io_interest::peer_shutdown, "peer_shutdown" })

enum class io_ready : std::uint8_t {
    read = 1U << 0U,
    write = 1U << 1U,
    peer_shutdown = 1U << 2U,
    error = 1U << 3U,
    hangup = 1U << 4U,
};
LINYAPS_ENABLE_BITMASK_ENUM(io_ready);
LINYAPS_REGISTER_ENUM_TABLE(io_ready,
                            5,
                            { io_ready::read, "read" },
                            { io_ready::write, "write" },
                            { io_ready::peer_shutdown, "peer_shutdown" },
                            { io_ready::error, "error" },
                            { io_ready::hangup, "hangup" })

using io_interests = utils::bitflags<io_interest>;
using io_readiness = utils::bitflags<io_ready>;

struct io_event
{
    os::file_descriptor_ref fd;
    io_readiness ready;
    bool scheduled{ false };
};

class event_loop;

class watcher
{
public:
    watcher() noexcept = default;
    ~watcher() noexcept;
    watcher(const watcher &) = delete;
    auto operator=(const watcher &) -> watcher & = delete;
    watcher(watcher &&) noexcept;
    auto operator=(watcher &&) noexcept -> watcher &;

    [[nodiscard]] auto active() const noexcept -> bool;

    [[nodiscard]] auto update(io_interests) -> os::Result<void>;

    auto schedule() -> void;

    [[nodiscard]] auto cancel() -> os::Result<void>;

private:
    friend class event_loop;
    watcher(event_loop &, std::uint64_t) noexcept;
    auto cancel_impl() noexcept -> std::error_code;

    event_loop *loop{ nullptr };
    std::uint64_t id{ 0 };
};

class event_loop
{
public:
    using clock = std::chrono::steady_clock;

    enum class priority : std::uint8_t { normal, high };

    enum class wait_result : std::uint8_t { completed, timed_out, stalled };

    event_loop();
    ~event_loop() noexcept;
    event_loop(const event_loop &) = delete;
    auto operator=(const event_loop &) -> event_loop & = delete;
    event_loop(event_loop &&) = delete;
    auto operator=(event_loop &&) -> event_loop & = delete;

    template <auto Method, typename T>
    [[nodiscard]] auto watch(os::file_descriptor_ref fd,
                             io_interests interest,
                             T &target,
                             priority value = priority::normal) & -> os::Result<watcher>
    {
        static_assert(is_strictly_nothrow_void_invocable_v<decltype(Method), T &, const io_event &>,
                      "watch callbacks must accept io_event by value or const reference, return "
                      "void, and be noexcept");
        static_assert(Method != nullptr, "watch callback must not be null");
        static_assert(!std::is_const_v<T>, "watch target must be mutable");

        return add(
          fd,
          interest,
          std::addressof(target),
          [](void *object, io_event event) noexcept {
              std::invoke(Method, *static_cast<T *>(object), std::as_const(event));
          },
          value);
    }

    template <typename Predicate>
    auto run_until(Predicate &&done, // NOLINT
                   std::optional<clock::time_point> deadline = std::nullopt) -> wait_result
    {
        static_assert(std::is_invocable_r_v<bool, Predicate &>, "predicate must return bool");
        using type = std::remove_cv_t<std::remove_reference_t<Predicate>>;
        if constexpr (std::is_pointer_v<type> && std::is_function_v<std::remove_pointer_t<type>>) {
            if (UNLIKELY(done == nullptr)) {
                throw std::logic_error("null event loop condition");
            }
        }

        auto condition = [&done]() -> bool {
            return std::invoke(done);
        };

        return drive(
          &condition,
          [](void *p) -> bool {
              return (*static_cast<decltype(condition) *>(p))();
          },
          deadline);
    }

private:
    friend class watcher;
    struct entry;

    struct pending_queue
    {
        // One live id per entry, stale zero slots are possible.
        static constexpr std::size_t headroom_per_entry = 3;

        [[nodiscard]] auto empty() const noexcept -> bool { return live == 0; }

        [[nodiscard]] auto size() const noexcept -> std::size_t { return ids.size(); }

        auto push(std::uint64_t id) -> std::size_t
        {
            ids.push_back(id);
            ++live;
            return ids.size() - 1;
        }

        auto erase(std::size_t index) noexcept -> void
        {
            if (ids[index] != 0) {
                ids[index] = 0;
                --live;
            }
        }

        [[nodiscard]] auto take(std::size_t index) noexcept -> std::uint64_t
        {
            const auto id = std::exchange(ids[index], 0);
            if (id != 0) {
                --live;
            }
            return id;
        }

        template <typename Update>
        auto compact(Update &&update) -> void // NOLINT
        {
            if (ids.size() <= 2 * live) {
                return;
            }

            std::size_t next{ 0 };
            for (const auto id : ids) {
                if (id == 0) {
                    continue;
                }

                ids[next] = id;
                update(id, next++);
            }

            ids.resize(next);
        }

        auto reserve_for(std::size_t entries) -> void
        {
            const auto needed = std::max(entries * headroom_per_entry, ids.size() + entries);
            if (ids.capacity() < needed) {
                ids.reserve(std::max(needed, ids.capacity() * 2));
            }
        }

    private:
        std::vector<std::uint64_t> ids;
        std::size_t live{ 0 };
    };

    template <typename Result, typename = void>
    struct has_void_result : std::false_type
    {
    };

    template <typename Result>
    struct has_void_result<Result, std::void_t<typename Result::type>>
        : std::is_same<typename Result::type, void>
    {
    };

    template <typename Fn, typename... Args>
    static constexpr bool is_strictly_void_invocable_v =
      has_void_result<std::invoke_result<Fn, Args...>>::value;

    template <typename Fn, typename... Args>
    static constexpr bool is_strictly_nothrow_void_invocable_v =
      is_strictly_void_invocable_v<Fn, Args...> && std::is_nothrow_invocable_v<Fn, Args...>;

    auto drive(void *, bool (*)(void *), std::optional<clock::time_point>) -> wait_result;
    auto add(os::file_descriptor_ref,
             io_interests,
             void *,
             void (*)(void *, io_event) noexcept,
             priority) -> os::Result<watcher>;
    auto find(std::uint64_t) noexcept -> entry *;
    auto require(std::uint64_t) -> entry &;
    auto update(std::uint64_t, io_interests) -> os::Result<void>;
    auto schedule(std::uint64_t) -> void;
    auto cancel(std::uint64_t) noexcept -> std::error_code;
    auto turn_once(std::optional<clock::time_point>) -> bool;

    std::array<pending_queue, 2> pending_;
    // Sorted by id, find() relies on this.
    std::vector<entry> entries_;
    std::size_t installed_{ 0 };
    std::uint64_t next_id_{ 1 };
    std::size_t watcher_owners_{ 0 };
    os::file_descriptor poll_;
    bool running_{ false };
};

} // namespace linyaps_box::infra
