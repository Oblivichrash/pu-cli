// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/command_router.hpp"
#include "pu/session/session.hpp"

#include "core/text.hpp"
#include "config/agent_summary.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/products/model_listing.hpp"

#include <sstream>

namespace pu {

namespace {

constexpr const char* kModelBindingHelp =
    "  /model-binding              Report the current agent's model binding\n"
    "  /model-binding <type> <model> [address]  Rebuild this agent's endpoint\n";

std::string DescribeError(const std::exception& e) {
  return std::string("Error: ") + e.what();
}

}  // namespace

CommandReply CommandRouter::Replied(std::string text) {
  return {.text = std::move(text), .routed = true, .ok = true};
}

CommandReply CommandRouter::Failed(std::string text) {
  return {.text = std::move(text), .routed = true, .ok = false};
}

CommandReply CommandRouter::NotACommand() { return {}; }

CommandReply CommandRouter::RequireMinArgs(Args args, size_t min, const std::string& usage) const {
  if (args.size() < min) return Failed(usage);
  return Replied("");
}

std::string CommandRouter::FormatUsage(const std::string& cmd, const std::string& usage) const {
  return "Usage: " + cmd + " " + usage;
}

const std::vector<std::string>& CommandRouter::CommandOrder() {
  static const std::vector<std::string> order = {"/help",     "/model-binding", "/agents",
                                                 "/models",   "/clear",   "/rewind",
                                                 "/reasoning"};
  return order;
}

CommandRouter::CommandRouter(Runtime& runtime) : runtime_(runtime) {
  commands_ = {
      {"/help",
       {"  /help                  Show this help message\n",
        [this](Args, Session&) { return Replied(Help()); }}},
      {"/model-binding",
       {kModelBindingHelp, [this](Args args, Session&) { return HandleModelBinding(args); }}},
      {"/agents",
       {"  /agents                Show the configured agent\n",
        [this](Args args, Session& session) { return HandleAgents(args, session); }}},
      {"/models",
       {"  /models                List the models the active agent's model binding reports\n"
        "  /models <agent>        List the models a named agent's model binding reports\n",
        [this](Args args, Session&) { return HandleModels(args); }}},
      {"/clear",
       {"  /clear                 Clear conversation history\n",
        [](Args, Session& session) {
          session.Messages().ClearHistory();
          session.ClearConversationIds();
          return Replied("Conversation history cleared.");
        }}},
      {"/rewind",
       {"  /rewind <turn>         Step back to before a turn; the next message replaces it\n",
        [this](Args args, Session& session) { return HandleRewind(args, session); }}},
      {"/reasoning",
       {"  /reasoning             Show the reasoning control this session asks for\n"
        "  /reasoning <effort>    off, minimal, low, medium, high, xhigh, max, ultra,\n"
        "                         or auto (the model binding decides)\n"
        "  /reasoning budget <n>  Set a reasoning token budget\n"
        "  /reasoning auto        Follow the agent's configuration again\n",
        [this](Args args, Session&) { return HandleReasoning(args); }}},
  };
}

CommandReply CommandRouter::Route(const std::string& input, Session& session) {
  const std::string trimmed(text::Trim(input));

  if (trimmed.empty() || trimmed[0] != '/') return NotACommand();

  const size_t space = trimmed.find(' ');
  const std::string cmd = space == std::string::npos ? trimmed : trimmed.substr(0, space);
  const std::string args_str = space == std::string::npos ? "" : trimmed.substr(space + 1);

  std::vector<std::string> args;
  if (!args_str.empty()) {
    std::istringstream iss(args_str);
    std::string arg;
    while (iss >> arg) {
      args.push_back(arg);
    }
  }

  if (const auto it = commands_.find(cmd); it != commands_.end()) {
    return it->second.run(args, session);
  }

  if (cmd == "/exit" || cmd == "/quit") return Replied("");

  return Failed("Unknown command: " + cmd);
}

std::string CommandRouter::Help() {
  std::ostringstream oss;
  oss << "Available commands:\n";
  for (const auto& cmd : CommandOrder()) {
    oss << commands_.at(cmd).help;
  }
  oss << "  /exit, /quit           Exit the chat\n";
  return oss.str();
}

CommandReply CommandRouter::HandleModelBinding(Args args) {
  if (args.empty()) {
    const products::ModelBinding cfg = runtime_.CurrentModelBinding();
    return Replied("Current model binding: " + std::string(products::ProductName(cfg.product)) +
                   " (model: " + cfg.model + ", address: " + cfg.address + ")");
  }

  const config::AgentEntry* agent_config = runtime_.Agents().AgentConfig(args[0]);
  if (agent_config) {
    try {
      runtime_.SwitchAgent(*agent_config);
    } catch (const std::exception& e) {
      return Failed(DescribeError(e));
    }
    return Replied("Switched to agent: " + args[0] + " (" +
                   std::string(products::ProductName(agent_config->model_binding.product)) + "/" +
                   agent_config->model_binding.model + ")");
  }

  const CommandReply enough =
      RequireMinArgs(args, 2, FormatUsage("/model-binding", "<type> <model> [address]"));
  if (!enough.text.empty()) return enough;

  if (args.size() > 3) {
    return Failed("Usage: /model-binding <type> <model> [address]. A key is set in agents.json, not here.");
  }

  const auto type = products::ParseProductId(args[0]);
  if (!type) {
    return Failed("Unknown type: " + args[0] + ". Use " + products::ProductNames() + ".");
  }

  products::ModelBinding new_cfg = runtime_.CurrentModelBinding();
  new_cfg.product = *type;
  new_cfg.protocol = products::DefaultRoute(*type).protocol;
  new_cfg.model = args[1];
  new_cfg.address.clear();
  if (args.size() > 2) new_cfg.address = args[2];
  if (new_cfg.address.empty()) new_cfg.address = products::DefaultAddressFor(*type);
  if (!new_cfg.context_window) new_cfg.context_window = config::kDefaultContextWindow;

  try {
    runtime_.SwitchModelBinding(new_cfg);
  } catch (const std::exception& e) {
    return Failed(DescribeError(e));
  }
  return Replied("Switched model binding to: " + args[0] + " (model: " + new_cfg.model +
                 ", address: " + new_cfg.address + ")");
}

CommandReply CommandRouter::HandleModels(Args args) {
  if (args.empty()) return ReportModels(runtime_.CurrentModelBinding());

  const config::AgentEntry* agent_config = runtime_.Agents().AgentConfig(args[0]);
  if (!agent_config) return Failed("Unknown agent: " + args[0]);
  return ReportModels(agent_config->model_binding);
}

CommandReply CommandRouter::ReportModels(const products::ModelBinding& cfg) {
  try {
    const std::vector<products::ModelEntry> models = llm::ListModels(cfg, runtime_.Http());
    return Replied(
        products::FormatModelList(models, products::ProductName(cfg.product), cfg.address, cfg.model));
  } catch (const std::exception& e) {
    return Failed(DescribeError(e));
  }
}

CommandReply CommandRouter::HandleAgents(Args, Session&) {
  return Replied(config::FormatAgent(runtime_.Agents()));
}

CommandReply CommandRouter::HandleRewind(Args args, Session& session) {
  const CommandReply enough = RequireMinArgs(args, 1, FormatUsage("/rewind", "<turn>"));
  if (!enough.text.empty()) return enough;

  size_t turn = 0;
  try {
    turn = static_cast<size_t>(std::stoul(args[0]));
  } catch (const std::exception&) {
    return Failed("Usage: /rewind <turn> (a positive number)");
  }

  bool rewound = false;
  try {
    rewound = session.Messages().RewindBefore(turn);
  } catch (const std::exception& e) {
    return Failed(DescribeError(e));
  }
  if (!rewound) return Failed("There is no turn " + args[0] + " in this conversation.");

  return Replied("Stepped back to before turn " + args[0] +
                 ". The next message replaces it; the turns after it stay in the file until "
                 "one does.");
}

CommandReply CommandRouter::HandleReasoning(Args args) {
  const products::ModelBinding binding = runtime_.CurrentModelBinding();
  const auto effort_text = [&] {
    const std::optional<products::ReasoningEffort> effort = runtime_.CurrentReasoningEffort();
    return effort ? std::string(products::ReasoningEffortName(*effort)) : std::string("auto");
  };
  const auto budget_text = [&] {
    const std::optional<int> budget = runtime_.CurrentReasoningBudget();
    return budget ? std::to_string(*budget) : std::string("auto");
  };

  if (args.empty()) {
    if (binding.Route().reasoning_control == products::ReasoningControl::kBudget) {
      return Replied("Reasoning budget: " + budget_text() +
                     (runtime_.ReasoningBudgetOverride() ? " (set for this session)"
                                                       : " (from the agent's configuration)"));
    }
    return Replied("Reasoning effort: " + effort_text() +
                   (runtime_.ReasoningEffortOverride() ? " (set for this session)"
                                                       : " (from the agent's configuration)"));
  }

  if (args[0] == "budget") {
    if (args.size() != 2) return Failed(FormatUsage("/reasoning", "budget <tokens>"));
    try {
      const int budget = std::stoi(args[1]);
      if (budget <= 0) return Failed("The reasoning budget must be a positive number of tokens.");
      runtime_.SetReasoningBudget(budget);
      return Replied("Reasoning budget: " + budget_text() + " for this session.");
    } catch (const std::exception&) {
      return Failed("The reasoning budget must be a positive whole number of tokens.");
    }
  }

  if (args.size() != 1) return Failed(FormatUsage("/reasoning", "[effort|auto|budget <tokens>]"));

  if (args[0] == "auto") {
    if (binding.Route().reasoning_control == products::ReasoningControl::kBudget) {
      runtime_.SetReasoningBudget(std::nullopt);
      return Replied("Reasoning budget follows the agent's configuration again (" +
                     budget_text() + ").");
    }
    runtime_.SetReasoningEffort(std::nullopt);
    return Replied("Reasoning effort follows the agent's configuration again (" +
                   effort_text() + ").");
  }

  const std::optional<products::ReasoningEffort> effort =
      products::ParseReasoningEffort(args[0]);
  if (!effort) return Failed("Unknown reasoning effort '" + args[0] + "'.");
  runtime_.SetReasoningEffort(effort);
  return Replied("Reasoning effort: " + effort_text() + " for this session.");
}

}  // namespace pu
