// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include <boost/json.hpp>

#include "pu/core/cancellation.hpp"
#include "pu/config/security_policy.hpp"

namespace pu {

struct Cost {
  double amount = 0.0;
  std::string unit;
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
  std::optional<Cost> cost;
  int prompt_tokens = 0;
  int completion_tokens = 0;
  int cached_tokens = 0;
  int turns = 0;
  bool stopped = false;
};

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
