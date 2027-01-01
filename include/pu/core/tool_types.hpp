// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include <boost/json.hpp>

#include "pu/core/cancellation.hpp"
#include "pu/core/content.hpp"

namespace pu {

struct SecurityPolicy {
  std::optional<std::string> sandbox_root;
  std::optional<std::size_t> max_command_length;
  std::vector<std::string> forbidden_patterns;
  std::vector<std::string> approval_patterns;
};

// How much command output one page shows and how many runs the pager keeps.
// agents.json carries it in the "paging" block; the pager and the tools that
// write to it enforce it.
struct PagerBudget {
  std::optional<std::size_t> page_lines;
  std::optional<std::size_t> max_lines;
  std::optional<std::size_t> page_bytes;
  std::optional<std::size_t> capture_bytes;
  std::optional<std::size_t> retain_bytes;
  std::optional<std::size_t> retain_buffers;
};

// How much a message may carry as attachments and how much of it stays
// readable. agents.json carries it in the "payloads" block; the runtime and
// the pager enforce it.
struct PayloadBudget {
  std::optional<std::size_t> retain_payload_bytes;
  std::optional<std::size_t> max_image_bytes;
  std::optional<std::size_t> max_audio_bytes;
  std::optional<std::size_t> max_payload_bytes;
};

struct Delegation {
  std::string agent;
  std::filesystem::path dir;
  std::string prompt;
  CancellationToken cancel_token;
  std::chrono::milliseconds timeout{0};
};

struct DelegationResult {
  std::string answer;
  std::string error;
  std::string agent;  // who answered: the child workspace's own agent name
  std::string model;  // and the model that answered, from the child's own file
  CostTally cost;     // what the child spent, by unit
  int prompt_tokens = 0;
  int completion_tokens = 0;
  int cached_tokens = 0;
  int turns = 0;
  bool stopped = false;
};

struct ToolContext {
  using Delegate = std::function<DelegationResult(const Delegation&)>;

  const SecurityPolicy* security = nullptr;
  Delegate delegate;

  struct Control {
    CancellationToken stop_token;
  };
  const Control* control = nullptr;

  struct Approval {
    std::function<bool(const std::string& command, std::string& note)> ask;
  };
  const Approval* approval = nullptr;

  // What the tools this turn ran have spent so far. A delegating tool charges the child's
  // usage here, and the executor adds it to the turn's own count once the loop ends.
  struct Spending {
    TokenUsage usage;
    int turns = 0;
  };
  Spending* spent = nullptr;
};

struct ToolDefinition {
  std::string name;
  std::string description;
  boost::json::value parameters;

  const boost::json::value& Parameters() const {
    static const boost::json::value kEmpty = boost::json::object{};
    return parameters.is_object() ? parameters : kEmpty;
  }
};

struct ToolCall {
  std::string id;
  std::string name;
  boost::json::value arguments;
};

}  // namespace pu
