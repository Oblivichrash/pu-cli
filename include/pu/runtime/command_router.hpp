// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "pu/products/model_binding.hpp"
#include "pu/runtime/command_context.hpp"
#include "pu/session/session.hpp"

namespace pu {

struct CommandReply {
  std::string text;
  bool routed = false;
  bool ok = true;
};

class CommandRouter {
 public:
  explicit CommandRouter(ICommandContext& context);

  CommandReply Route(const std::string& input, Session& session);

  std::string Help();

 private:
  using Args = std::span<const std::string>;

  struct Command {
    std::string help;
    std::function<CommandReply(Args, Session&)> run;
  };

  static const std::vector<std::string>& CommandOrder();

  static CommandReply Replied(std::string text);
  static CommandReply Failed(std::string text);
  static CommandReply NotACommand();

  CommandReply RequireMinArgs(Args args, size_t min, const std::string& usage) const;
  std::string FormatUsage(const std::string& cmd, const std::string& usage) const;

  CommandReply HandleModelBinding(Args args);
  CommandReply HandleModels(Args args);
  CommandReply ReportModels(const products::ModelBinding& cfg);
  CommandReply HandleAgents(Args args, Session& session);
  CommandReply HandleRewind(Args args, Session& session);
  CommandReply HandleReasoning(Args args);

  ICommandContext& context_;
  std::unordered_map<std::string, Command> commands_;
};

}  // namespace pu
