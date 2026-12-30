// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <string_view>

#include <boost/json.hpp>

namespace pu::llm {

enum class ToolArgumentsKind {
  kObject,      // input is object/array, passed through
  kParsedJson,  // input is a string that parses as JSON
  kRawString,   // input is a string that fails to parse, kept raw
  kInvalid,     // missing, null, or neither string nor object/array
};

struct ToolArgumentsParseResult {
  ToolArgumentsKind kind = ToolArgumentsKind::kInvalid;
  boost::json::value value;   // null when kInvalid
  std::string raw;            // original text when kRawString
};

// Lenient parse of a tool arguments field from a JSON value.
// No exceptions, no logging, no finish_reason awareness; strategy branches stay at call sites.
ToolArgumentsParseResult ParseToolArguments(const boost::json::value& field);

// Lenient parse of a tool arguments field from an extracted string.
// Equivalent to the boost::json::value overload; avoids a useless value wrap at call sites.
ToolArgumentsParseResult ParseToolArguments(std::string_view text);

}  // namespace pu::llm
