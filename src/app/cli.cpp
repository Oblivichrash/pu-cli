// SPDX-License-Identifier: GPL-3.0-only
#include "pu/app/cli.hpp"

#include <exception>
#include <filesystem>
#include <functional>
#include <iostream>
#include <optional>
#include <sstream>
#include <set>
#include <string>
#include <vector>

#include <spdlog/spdlog.h>

#include "pu/config/agents.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/core/platform.hpp"
#include "pu/runtime/command_router.hpp"
#include "pu/llm/model_check.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/llm/field_capture.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/tools/sse_command.hpp"

#include "app/cli_output.hpp"
#include "app/cli_status.hpp"

namespace pu::cli {

int WithInitializedRuntime(Runtime& runtime, const std::function<int()>& body,
                           bool ephemeral) {
  try {
    if (ephemeral) runtime.SetEphemeral();
    runtime.Initialize();
    const int status = body();
    runtime.Shutdown();
    return status;
  } catch (const std::system_error& e) {
    std::cerr << e.what() << "\n";
    // Every command in this frame has finished initializing before its body runs. A failure
    // that escapes here is therefore the configuration this frame was asked to load or a
    // failure with no call site to own it; neither is the provider's to answer for.
    return status::kUsage;
  }
}

CommandLine BuildCommandLine() {
  struct CommandSpec {
    const char* name;
    const char* summary;
    bool developer = false;
    const char* hint = nullptr;
  };

  const std::vector<CommandSpec> commands = {
      {"agents", "list the agents in agents.json and the vendor each one names"},
      {"ask", "send one prompt to an agent and print the answer"},
      {"chat", "hold a conversation: one turn per line, until you leave"},
      {"check", "read agents.json and report what it resolves to, without asking a provider"},
      {"delegate",
       "have another agent answer one question, in a turn of its own", false,
       "Offered by hand so that a delegation a model made can be reproduced: without it, the "
       "only way to repeat one is to read a log and guess. For an ordinary question about "
       "this workspace, `pu ask` is the command -- this one names an agent that must exist "
       "and spends a turn of its own."},
      {"models", "list the models a vendor offers, or one agents.json entry for one of them"},
      {"probe",
       "capture a vendor's raw stream and summarise the fields it sent (developer tool)", true,
       "Reads agents.json for the vendor, its key and its model: what is asked of a provider "
       "that is already configured. `pu sse` takes a URL and headers instead, for a feed that "
       "is not a chat turn."},
      {"serve", "address the page and the API that a browser talks to"},
      {"setup",
       "ask the questions agents.json answers -- vendor, URL, key, model -- and write it"},
      {"sse",
       "read a server-sent-event stream and print each event", false,
       "A plain client: the URL, the method and the headers are yours, and no agents.json is "
       "read. To capture what a configured vendor sends, ask for one token, use `pu probe`."},
  };

  std::string command_hint = "command to execute (";
  bool first = true;
  for (const CommandSpec& command : commands) {
    if (command.developer) continue;
    command_hint += (first ? "" : "/") + std::string(command.name);
    first = false;
  }
  command_hint += ")";

  const std::vector<tools::OptionSpec> global_options = {
      {"help,h", "show help message", tools::Arity::kNone},
      {"version", "show version and exit", tools::Arity::kNone},
      {"directory,C", "run as if started in DIR", tools::Arity::kOne},
      {"command", command_hint.c_str(), tools::Arity::kOne},
  };

  const tools::OptionSpec vendor_option{
      "vendor", "read this vendor's own address and key instead of the agent's endpoint", tools::Arity::kOne};
  const tools::OptionSpec model_option{
      "model", "model to use with --vendor; a vendor names an address, not a model", tools::Arity::kOne};

  const std::map<std::string, std::vector<tools::OptionSpec>> option_table = {
      {"agents", {{"json", "the shape GET /api/agents answers with, for a pipe", tools::Arity::kNone}}},
      {"ask",
       {{"prompt", "prompt to send; '-' or a piped stdin reads it from there", tools::Arity::kOne},
        {"image", "a picture to put on the message, repeated for each one", tools::Arity::kMany},
        {"file", "a file to put on the message, repeated for each one", tools::Arity::kMany},
        {"show-usage", "print the tokens and price this turn cost, on stderr", tools::Arity::kNone}}},
      {"chat",
       {{"image", "a picture to put on the first message, repeated for each one", tools::Arity::kMany},
        {"file", "a file to put on the first message, repeated for each one", tools::Arity::kMany}}},
      {"delegate",
       {{"agent", "the agent to ask", tools::Arity::kOne},
        {"prompt", "the whole question", tools::Arity::kOne},
        {"show-usage", "print the tokens and price this turn cost, on stderr", tools::Arity::kNone}}},
      {"models",
       {vendor_option, model_option,
        {"detail", "ids (default) for what you can pick, caps for the columns that decide "
                   "between two models",
         tools::Arity::kOne},
        {"entry", "print an agents.json entry for this model id, ready to paste; implies "
                  "--detail entry",
         tools::Arity::kOne},
        {"verify", "ask each listed model for one token and report what answered", tools::Arity::kNone}}},
      {"probe",
       {vendor_option, model_option,
        {"out", "directory the raw stream is written to (default ./provider-probes)", tools::Arity::kOne},
        {"no-save", "print the summary without writing the raw stream", tools::Arity::kNone},
        {"listing", "probe the model listing instead of the stream", tools::Arity::kNone}}},
      {"check",
       {{"config", "agents.json to read (default: ./.pu/agents.json, then ~/.pu/)", tools::Arity::kOne}}},
      {"sse", std::vector<tools::OptionSpec>(tools::SseOptionSpecs().begin(),
                                              tools::SseOptionSpecs().end())},
      {"serve",
       {{"bind", "interface to listen on (default 127.0.0.1)", tools::Arity::kOne},
        {"port", "port to listen on (default 8080)", tools::Arity::kOne}}},
      {"setup", {}},
  };

  CommandLine line;

  const auto declare = [](boost::program_options::options_description& into,
                           const tools::OptionSpec& option) { tools::Declare(into, option); };

  for (const tools::OptionSpec& option : global_options) declare(line.all, option);

  std::set<std::string> declared;
  for (const tools::OptionSpec& option : global_options) declared.insert(option.name);
  for (const auto& [command, options] : option_table) {
    (void)command;
    for (const tools::OptionSpec& option : options) {
      if (declared.count(option.name) > 0) continue;
      declare(line.all, option);
      declared.insert(option.name);
    }
  }

  auto long_name_of = [](const std::string& declared_name) {
    return declared_name.substr(0, declared_name.find(','));
  };

  auto fill_page = [&](boost::program_options::options_description& description,
                       std::vector<std::string> wanted) {
    wanted.insert(wanted.begin(), "help");
    for (const std::string& name : wanted) {
      for (const auto& option : line.all.options()) {
        if (option->long_name() == name) {
          description.add(option);
          break;
        }
      }
    }
  };

  std::vector<std::string> shared_names;
  for (const tools::OptionSpec& option : global_options) {
    const std::string name = long_name_of(option.name);
    if (name != "command" && name != "help") shared_names.push_back(name);
  }

  for (const auto& [command, options] : option_table) {
    std::vector<std::string> names = shared_names;
    for (const tools::OptionSpec& option : options) names.push_back(long_name_of(option.name));
    auto [it, inserted] =
        line.per_command.try_emplace(command, boost::program_options::options_description{
                                                  "Global options"});
    (void)inserted;
    fill_page(it->second, std::move(names));
  }

  fill_page(line.global, std::move(shared_names));

  boost::program_options::positional_options_description positional;
  positional.add("command", 1);
  positional.add("prompt", 1);
  line.positional = std::move(positional);

  for (const CommandSpec& command : commands) {
    line.commands.push_back(
        {command.name, command.summary, command.developer, command.hint ? command.hint : ""});
  }
  return line;
}

const boost::program_options::options_description& CommandLine::HelpFor(
    const std::string& command) const {
  const auto it = per_command.find(command);
  return it == per_command.end() ? all : it->second;
}

std::string CommandLine::HintFor(const std::string& command) const {
  for (const CommandSummary& summary : commands) {
    if (summary.name == command) return summary.hint;
  }
  return "";
}

namespace {

std::string CommandList(const CommandLine& line) {
  std::ostringstream printed;
  printed << "commands:\n";
  for (const CommandLine::CommandSummary& command : line.commands) {
    if (command.developer) continue;
    printed << "  " << command.name;
    printed << std::string(command.name.size() < 8 ? 8 - command.name.size() : 1, ' ');
    printed << command.summary << "\n";
  }
  printed << "\npu <command> --help names the flags that command takes.";
  return printed.str();
}

}  // namespace

std::string TopLevelPage(const CommandLine& line) {
  std::ostringstream printed;
  printed << CommandList(line) << "\n\n" << line.global;
  return printed.str();
}

}  // namespace pu::cli
