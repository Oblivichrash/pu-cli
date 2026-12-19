// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/cancellation.hpp"
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <boost/json.hpp>
#include <spdlog/spdlog.h>

#include "pu/config/security_policy.hpp"

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/llm/llm_types.hpp"

namespace pu {

struct DelegationRequest {
  std::string agent;
  std::filesystem::path dir;
  std::string prompt;
  CancellationToken cancel_token;
  std::chrono::milliseconds timeout{0};
};

struct DelegationReply {
  std::string answer;
  std::string error;
  std::string agent;  // who answered: the child workspace's own agent name
  std::string model;  // and the model that answered, from the child's own file
  std::optional<Cost> cost;
  int prompt_tokens = 0;
  int completion_tokens = 0;
  int cached_tokens = 0;
  int turns = 0;
  bool stopped = false;
};

using Delegation = DelegationRequest;
using DelegationResult = DelegationReply;

struct ToolContext {
  using Delegate = std::function<DelegationResult(const Delegation&)>;

  const config::SecurityPolicy* security = nullptr;
  Delegate delegate;

  struct Control {
    CancellationToken stop_token;
  };
  const Control* control = nullptr;

  struct Approval {
    std::function<bool(const std::string& command, std::string& note)> ask;
  };
  const Approval* approval = nullptr;

  struct Spending {
    int prompt_tokens = 0;
    int completion_tokens = 0;
    int cached_tokens = 0;
    std::optional<Cost> cost;
    int turns = 0;
  };
  Spending* spent = nullptr;
};

class Tool {
 public:
  virtual ~Tool() = default;

  virtual std::string Name() const = 0;
  virtual std::string Description() const = 0;
  virtual boost::json::value ParametersSchema() const = 0;
  virtual std::string Execute(const boost::json::value& args, ToolContext& ctx) = 0;
};

namespace tools {

enum class Refusal {
  kNone,
  kPolicy,      // a forbidden pattern, a dangerous command, or a user who said no
  kNobodyToAsk, // approval required, and no channel to ask on
};

struct ToolResult {
  bool valid = false;
  bool success = false;
  bool blocked = false;  // refused by policy before the command ran; error says why
  Refusal refusal = Refusal::kNone;
  std::string output;    // everything the command itself printed, merged stream
  std::string error;     // the tool layer's verdict: why it failed or was refused
  int exit_code = 0;     // the command's own exit code, or -1 when it never ran
  boost::json::value page;
  boost::json::value agent;  // delegated asks: the child agent's name and model
};

inline std::string MakeToolResultJson(bool success, const std::string& output,
                                      const std::string& error, int exit_code,
                                      bool blocked = false,
                                      Refusal refusal = Refusal::kNone,
                                      const boost::json::object* extra = nullptr) {
  boost::json::object j = {
      {"success", success},
      {"blocked", blocked},
      {"output", text::SanitizeUtf8(output)},
      {"error", text::SanitizeUtf8(error)},
      {"exit_code", exit_code},
  };
  if (refusal == Refusal::kNobodyToAsk) j["refusal"] = "nobody_to_ask";
  if (extra != nullptr) {
    for (const auto& field : *extra) j[field.key()] = field.value();
  }
  return boost::json::serialize(j);
}

inline std::string MakeRefusal(const std::string& error, bool blocked = false,
                               Refusal refusal = Refusal::kNone) {
  return MakeToolResultJson(false, "", error, -1, blocked, refusal);
}

inline std::string QuoteJoin(const std::vector<std::string>& names) {
  std::string joined;
  for (const auto& name : names) {
    if (!joined.empty()) joined += ", ";
    joined += '"' + name + '"';
  }
  return joined;
}

inline ToolResult ParseToolResult(const std::string& raw) {
  ToolResult r;
  try {
    auto j = boost::json::parse(raw);
    if (j.is_object() && j.as_object().contains("success")) {
      r.valid = true;
      r.success = boost::json::value_to<bool>(j.at("success"));
      r.blocked = json::ValueOrDefault<bool>(j, "blocked", false);
      const std::string refusal = json::ValueOrDefault<std::string>(j, "refusal", "");
      r.refusal = refusal == "nobody_to_ask" ? Refusal::kNobodyToAsk
                  : r.blocked                  ? Refusal::kPolicy
                                               : Refusal::kNone;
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

}  // namespace tools

}  // namespace pu
