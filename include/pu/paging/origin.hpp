// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include <boost/json.hpp>

namespace pu::paging {

struct Origin {
  std::string source;
  std::string buffer;
  std::size_t rank = 0;
};

std::optional<Origin> OriginOf(std::string_view receipt);

boost::json::value OriginToJson(const Origin& origin);
std::optional<Origin> OriginFromJson(const boost::json::value& value);

}  // namespace pu::paging
