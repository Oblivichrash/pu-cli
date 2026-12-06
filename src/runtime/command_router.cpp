// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/command_router.hpp"
#include "pu/session/session.hpp"
#include "pu/core/base.hpp"
#include "pu/core/text.hpp"
#include "pu/app/agent_summary.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/llm/model_listing.hpp"

#include <sstream>

namespace pu {

namespace {

constexpr const char* kEndpointHelp =
    "  /endpoint              Report the current agent's endpoint\n"
    "  /endpoint <type> <model> [address]  Rebuild this agent's endpoint\n";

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
  static const std::vector<std::string> order = {"/help",     "/endpoint", "/agents",
                                                 "/models",   "/clear",   "/rewind",
                                                 "/thinking"};
  return order;
}

CommandRouter::CommandRouter(Runtime& runtime) : runtime_(runtime) {
  commands_ = {
      {"/help",
       {"  /help                  Show this help message\n",
        [this](Args, Session&) { return Replied(Help()); }}},
      {"/endpoint",
       {kEndpointHelp, [this](Args args, Session&) { return HandleEndpoint(args); }}},
      {"/agents",
       {"  /agents                Show the configured agent\n",
        [this](Args args, Session& session) { return HandleAgents(args, session); }}},
      {"/models",
       {"  /models                List the models the active agent's endpoint reports\n"
        "  /models <agent>        List the models a named agent's endpoint reports\n",
        [this](Args args, Session&) { return HandleModels(args); }}},
      {"/clear",
       {"  /clear                 Clear conversation history\n",
        [](Args, Session& session) {
          session.Messages().ClearHistory();
          return Replied("Conversation history cleared.");
        }}},
      {"/rewind",
       {"  /rewind <turn>         Step back to before a turn; the next message replaces it\n",
        [this](Args args, Session& session) { return HandleRewind(args, session); }}},
      {"/thinking",
       {"  /thinking              Show the thinking level this session asks for\n"
        "  /thinking <level>      none, minimal, low, medium, high, xhigh, max, ultra,\n"
        "                         or default (the endpoint decides)\n"
        "  /thinking auto         Follow the agent's configuration again\n",
        [this](Args args, Session&) { return HandleThinking(args); }}},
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

CommandReply CommandRouter::HandleEndpoint(Args args) {
  if (args.empty()) {
    const model::Endpoint cfg = runtime_.CurrentEndpoint();
    return Replied("Current endpoint: " + std::string(model::VendorName(cfg.vendor)) +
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
                   std::string(model::VendorName(agent_config->endpoint.vendor)) + "/" +
                   agent_config->endpoint.model + ")");
  }

  const CommandReply enough =
      RequireMinArgs(args, 2, FormatUsage("/endpoint", "<type> <model> [address]"));
  if (!enough.text.empty()) return enough;

  if (args.size() > 3) {
    return Failed("Usage: /endpoint <type> <model> [address]. A key is set in agents.json, not here.");
  }

  const auto type = model::ParseVendorId(args[0]);
  if (!type) {
    return Failed("Unknown type: " + args[0] + ". Use " + model::VendorNames() + ".");
  }

  model::Endpoint new_cfg;
  new_cfg.vendor = *type;
  new_cfg.model = args[1];
  if (args.size() > 2) new_cfg.address = args[2];
  if (new_cfg.address.empty()) new_cfg.address = model::DefaultAddressFor(*type);

  try {
    runtime_.SwitchEndpoint(new_cfg);
  } catch (const std::exception& e) {
    return Failed(DescribeError(e));
  }
  return Replied("Switched endpoint to: " + args[0] + " (model: " + new_cfg.model +
                 ", address: " + new_cfg.address + ")");
}

CommandReply CommandRouter::HandleModels(Args args) {
  if (args.empty()) return ReportModels(runtime_.CurrentEndpoint());

  const config::AgentEntry* agent_config = runtime_.Agents().AgentConfig(args[0]);
  if (!agent_config) return Failed("Unknown agent: " + args[0]);
  return ReportModels(agent_config->endpoint);
}

CommandReply CommandRouter::ReportModels(const model::Endpoint& cfg) {
  try {
    const std::vector<model::ModelEntry> models = llm::ListModels(cfg, runtime_.Http());
    return Replied(
        llm::FormatModelList(models, model::VendorName(cfg.vendor), cfg.address, cfg.model));
  } catch (const std::exception& e) {
    return Failed(DescribeError(e));
  }
}

CommandReply CommandRouter::HandleAgents(Args, Session&) {
  return Replied(app::FormatAgent(app::SummarizeAgent(runtime_.Agents())));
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

CommandReply CommandRouter::HandleThinking(Args args) {
  const auto current = [&] {
    return std::string(ThinkingLevelName(runtime_.CurrentThinkingLevel()));
  };

  if (args.empty()) {
    return Replied("Thinking: " + current() + (runtime_.ThinkingOverride()
                                                   ? " (set for this session)"
                                                   : " (from the agent's configuration)"));
  }

  if (args.size() > 1) return Failed(FormatUsage("/thinking", "[level|auto]"));

  if (args[0] == "auto") {
    runtime_.SetThinkingLevel(std::nullopt);
    return Replied("Thinking follows the agent's configuration again (" + current() + ").");
  }

  if (args[0] != "default" && ParseThinkingLevel(args[0]) == ThinkingLevel::kServerDefault) {
    return Failed("Unknown thinking level: " + args[0] +
                  ". Use none, minimal, low, medium, high, xhigh, max, ultra, default or auto.");
  }

  runtime_.SetThinkingLevel(ParseThinkingLevel(args[0]));
  return Replied("Thinking: " + current() + " for this session.");
}

}  // namespace pu
