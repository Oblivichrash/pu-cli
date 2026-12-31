// SPDX-License-Identifier: GPL-3.0-only
#include "cli/cli.hpp"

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
#include "pu/products/model_binding.hpp"
#include "pu/core/platform.hpp"
#include "pu/runtime/command_router.hpp"
#include "llm/model_check.hpp"
#include "pu/products/model_listing.hpp"
#include "llm/field_capture.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/runtime/runtime.hpp"
#include "cli/sse_command.hpp"

#include "cli/cli_output.hpp"
#include "cli/cli_status.hpp"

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
      {"agents", "show the configured agent and the product that answers it"},
      {"ask", "send one prompt to an agent and print the answer"},
      {"chat", "hold a conversation: one turn per line, until you leave"},
      {"check", "read agents.json and report what it resolves to, without asking a provider"},
      {"delegate",
       "have another agent answer one question, in a turn of its own", false,
       "Offered by hand so that a delegation a model made can be reproduced: without it, the "
       "only way to repeat one is to read a log and guess. For an ordinary question about "
       "this workspace, `pu ask` is the command -- this one names an agent that must exist "
       "and spends a turn of its own."},
      {"models", "list the models a product offers, or one agents.json entry for one of them"},
      {"probe",
       "capture a product's raw stream and summarise the fields it sent (developer tool)", true,
       "Reads agents.json for the product, its key and its model: what is asked of a provider "
       "that is already configured. `pu sse` takes a URL and headers instead, for a feed that "
       "is not a chat turn."},
      {"serve", "address the page and the API that a browser talks to"},
      {"setup",
       "ask the questions agents.json answers -- product, URL, key, model -- and write it"},
      {"sse",
       "read a server-sent-event stream and print each event", false,
       "A plain client: the URL, the method and the headers are yours, and no agents.json is "
       "read. To capture what a configured product sends, ask for one token, use `pu probe`."},
  };

  std::string command_hint = "command to execute (";
  bool first = true;
  for (const CommandSpec& command : commands) {
    if (command.developer) continue;
    command_hint += (first ? "" : "/") + std::string(command.name);
    first = false;
  }
  command_hint += ")";

  const std::vector<cli::OptionSpec> global_options = {
      {"help,h", "show help message", cli::Arity::kNone},
      {"version", "show version and exit", cli::Arity::kNone},
      {"directory,C", "run as if started in DIR", cli::Arity::kOne},
      {"command", command_hint.c_str(), cli::Arity::kOne},
  };

  const cli::OptionSpec product_option{
      "product", "read this product's own address and key instead of the agent's endpoint", cli::Arity::kOne};
  const cli::OptionSpec model_option{
      "model", "model to use with --product; a product names an address, not a model", cli::Arity::kOne};

  const std::map<std::string, std::vector<cli::OptionSpec>> option_table = {
      {"agents", {{"json", "print the configured agent as one JSON object, for a pipe", cli::Arity::kNone}}},
      {"ask",
       {{"prompt", "prompt to send; '-' or a piped stdin reads it from there", cli::Arity::kOne},
        {"image", "a picture to put on the message, repeated for each one", cli::Arity::kMany},
        {"file", "a file to put on the message, repeated for each one", cli::Arity::kMany},
        {"show-usage", "print the tokens and price this turn cost, on stderr", cli::Arity::kNone}}},
      {"chat",
       {{"image", "a picture to put on the first message, repeated for each one", cli::Arity::kMany},
        {"file", "a file to put on the first message, repeated for each one", cli::Arity::kMany}}},
      {"delegate",
       {{"agent", "the agent to ask", cli::Arity::kOne},
        {"prompt", "the whole question", cli::Arity::kOne},
        {"show-usage", "print the tokens and price this turn cost, on stderr", cli::Arity::kNone}}},
      {"models",
       {product_option, model_option,
        {"detail", "ids (default) for what you can pick, caps for the columns that decide "
                   "between two models",
         cli::Arity::kOne},
        {"entry", "print an agents.json entry for this model id, ready to paste; implies "
                  "--detail entry",
         cli::Arity::kOne},
        {"describe", "print every field this build reads for one model id", cli::Arity::kOne},
        {"verify", "ask each listed model for one token and report what answered", cli::Arity::kNone}}},
      {"probe",
       {product_option, model_option,
        {"out", "directory the raw stream is written to (default ./provider-probes)", cli::Arity::kOne},
        {"no-save", "print the summary without writing the raw stream", cli::Arity::kNone},
        {"listing", "probe the model listing instead of the stream", cli::Arity::kNone}}},
      {"check",
       {{"config", "agents.json to read (default: ./.pu/agents.json, then ~/.pu/)", cli::Arity::kOne}}},
      {"sse", std::vector<cli::OptionSpec>(cli::SseOptionSpecs().begin(),
                                              cli::SseOptionSpecs().end())},
      {"serve",
       {{"bind", "interface to listen on (default 127.0.0.1)", cli::Arity::kOne},
        {"port", "port to listen on (default 8080)", cli::Arity::kOne}}},
      {"setup", {}},
  };

  CommandLine line;

  const auto declare = [](boost::program_options::options_description& into,
                           const cli::OptionSpec& option) { cli::Declare(into, option); };

  for (const cli::OptionSpec& option : global_options) declare(line.all, option);

  std::set<std::string> declared;
  for (const cli::OptionSpec& option : global_options) declared.insert(option.name);
  for (const auto& [command, options] : option_table) {
    (void)command;
    for (const cli::OptionSpec& option : options) {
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
  for (const cli::OptionSpec& option : global_options) {
    const std::string name = long_name_of(option.name);
    if (name != "command" && name != "help") shared_names.push_back(name);
  }

  for (const auto& [command, options] : option_table) {
    std::vector<std::string> names = shared_names;
    for (const cli::OptionSpec& option : options) names.push_back(long_name_of(option.name));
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
