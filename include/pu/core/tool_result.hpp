// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <vector>

#include <boost/json.hpp>

namespace pu {

enum class ToolRefusal {
  kNone,
  kPolicy,      // a forbidden pattern, a dangerous command, or a user who said no
  kNobodyToAsk, // approval required, and no channel to ask on
};

struct ToolResult {
  bool valid = false;
  bool success = false;
  bool blocked = false;  // refused by policy before the command ran; error says why
  ToolRefusal refusal = ToolRefusal::kNone;
  std::string output;    // everything the command itself printed, merged streams
  std::string error;     // the tool layer's verdict: why it failed or was refused
  int exit_code = 0;     // the command's own exit code, or -1 when it never ran
  boost::json::value page;
  boost::json::value agent;  // delegated asks: the child agent's name and model
};

std::string MakeToolResultJson(bool success, const std::string& output,
                               const std::string& error, int exit_code,
                               bool blocked = false,
                               ToolRefusal refusal = ToolRefusal::kNone,
                               const boost::json::object* extra = nullptr);

std::string MakeToolRefusal(const std::string& error, bool blocked = false,
                            ToolRefusal refusal = ToolRefusal::kNone);

std::string QuoteJoin(const std::vector<std::string>& names);

ToolResult ParseToolResult(const std::string& raw);

}  // namespace pu
