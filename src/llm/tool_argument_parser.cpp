// SPDX-License-Identifier: GPL-3.0-only
#include "llm/tool_argument_parser.hpp"

#include "pu/core/json.hpp"

namespace pu::llm {

ToolArgumentsParseResult ParseToolArguments(const boost::json::value& field) {
  ToolArgumentsParseResult result;

  if (field.is_null()) {
    result.kind = ToolArgumentsKind::kInvalid;
    return result;
  }

  if (field.is_object() || field.is_array()) {
    result.kind = ToolArgumentsKind::kObject;
    result.value = field;
    return result;
  }

  if (!field.is_string()) {
    result.kind = ToolArgumentsKind::kInvalid;
    return result;
  }

  const std::string text = boost::json::value_to<std::string>(field);
  return ParseToolArguments(std::string_view(text));
}

ToolArgumentsParseResult ParseToolArguments(std::string_view text) {
  ToolArgumentsParseResult result;

  if (text.empty()) {
    result.kind = ToolArgumentsKind::kInvalid;
    return result;
  }

  if (const std::optional<boost::json::value> parsed = json::TryParse(text)) {
    result.kind = ToolArgumentsKind::kParsedJson;
    result.value = std::move(*parsed);
    return result;
  }

  result.kind = ToolArgumentsKind::kRawString;
  result.raw = text;
  return result;
}

}  // namespace pu::llm
