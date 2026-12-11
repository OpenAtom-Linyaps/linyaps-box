// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#pragma once

#include "linyaps_box/utils/enum_traits.h"
#include "linyaps_box/utils/integral.h"
#include "linyaps_box/utils/utils.h"

#include <CLI/CLI.hpp>

#include <charconv>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace linyaps_box::command {

template <typename E>
auto enum_transformer(bool ignore_case) -> CLI::Validator
{
    const auto &table = utils::enum_table_v<E>;

    std::string description;
    description.reserve(table.entries().size() * 8);

    for (const auto &entry : table.entries()) {
        if (!description.empty()) {
            description += ", ";
        }

        description.append(entry.name);
    }

    return CLI::Validator(
      [ignore_case](std::string &input) -> std::string {
          const auto &entries = utils::enum_table_v<E>.entries();
          for (const auto &entry : entries) {
              const auto matches = ignore_case ? utils::equals_ignore_ascii_case(entry.name, input)
                                               : entry.name == input;
              if (!matches) {
                  continue;
              }

              utils::chars_buffer_t<E> buffer{ };
              const auto [end, ec] =
                std::to_chars(buffer.data(),
                              buffer.data() + buffer.size(),
                              static_cast<utils::underlying_or_self_t<E>>(entry.value));
              if (ec != std::errc{ }) {
                  return "invalid value: " + input;
              }

              input.assign(buffer.data(), static_cast<std::size_t>(end - buffer.data()));
              return { };
          }

          return "invalid value: " + input;
      },
      std::move(description),
      std::string{ table.type_name() });
}

template <typename E>
auto enum_name(E value) -> std::string_view
{
    using namespace std::string_view_literals;
    return utils::enum_table_v<E>.to_name(value).value_or("unknown"sv);
}

} // namespace linyaps_box::command
