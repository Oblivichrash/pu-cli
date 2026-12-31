// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/tool_result.hpp"

#include <exception>
#include <utility>

#include <spdlog/spdlog.h>

#include "pu/core/text.hpp"
#include "pu/core/json.hpp"

namespace pu {

std::string MakeToolResultJson(bool success, const std::string& output,
                               const std::string& error, int exit_code,
                               bool blocked, ToolRefusal refusal,
                               const boost::json::object* extra) {
  boost::json::object j = {
      {"success", success},
      {"blocked", blocked},
      {"output", text::SanitizeUtf8(output)},
      {"error", text::SanitizeUtf8(error)},
      {"exit_code", exit_code},
  };
  if (refusal == ToolRefusal::kNobodyToAsk) j["refusal"] = "nobody_to_ask";
  if (extra != nullptr) {
    for (const auto& field : *extra) j[field.key()] = field.value();
  }
  return boost::json::serialize(j);
}

std::string MakeToolRefusal(const std::string& error, bool blocked,
                            ToolRefusal refusal) {
  return MakeToolResultJson(false, "", error, -1, blocked, refusal);
}

std::string QuoteJoin(const std::vector<std::string>& names) {
  std::string joined;
  for (const auto& name : names) {
    if (!joined.empty()) joined += ", ";
    joined += '"' + name + '"';
  }
  return joined;
}

ToolResult ParseToolResult(const std::string& raw) {
  ToolResult r;
  try {
    auto j = boost::json::parse(raw);
    if (j.is_object() && j.as_object().contains("success")) {
      r.valid = true;
      r.success = boost::json::value_to<bool>(j.at("success"));
      r.blocked = json::ValueOrDefault<bool>(j, "blocked", false);
      const std::string refusal =
          json::ValueOrDefault<std::string>(j, "refusal", "");
      r.refusal = refusal == "nobody_to_ask"   ? ToolRefusal::kNobodyToAsk
                  : r.blocked                  ? ToolRefusal::kPolicy
                                               : ToolRefusal::kNone;
      r.output = json::ValueOrDefault<std::string>(j, "output", "");
      r.error = json::ValueOrDefault<std::string>(j, "error", "");
      r.exit_code = json::ValueOrDefault<int>(j, "exit_code", 0);
      const boost::json::object& obj = j.as_object();
      if (obj.contains("agent")) r.agent = obj.at("agent");
      if (obj.contains("lines") || obj.contains("stored")) {
        boost::json::object page;
        for (const char* key : {"lines", "stored", "read_more", "buffer"}) {
          if (obj.contains(key)) page[key] = obj.at(key);
        }
        r.page = std::move(page);
      }
    }
  } catch (const std::exception& e) {
    spdlog::debug("Tool result is not structured JSON: {}", e.what());
  }
  return r;
}

}  // namespace pu
