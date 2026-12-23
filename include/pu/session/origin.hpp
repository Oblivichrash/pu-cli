// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include <boost/json.hpp>

namespace pu::session {

// Where a stored result came from: the source key it was stored under, the buffer
// id its receipt names, and the receipt's order among the conversation's results.
struct Origin {
  std::string source;
  std::string buffer;
  std::size_t rank = 0;
};

// Reads the provenance out of a tool receipt -- the JSON envelope a paged tool
// result carries -- and answers nothing when the text is not a receipt.
std::optional<Origin> OriginOf(std::string_view receipt);

// The persisted form: a message record carries one origin beside its receipt.
boost::json::value OriginToJson(const Origin& origin);
std::optional<Origin> OriginFromJson(const boost::json::value& value);

// What an older result's receipt carries once a newer one has replaced or
// shrunk it.
std::string SupersededReceipt(std::string_view receipt, std::string_view superseded_by);
std::string TombstonedReceipt(std::string_view receipt);

}  // namespace pu::session
