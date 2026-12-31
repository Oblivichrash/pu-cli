// SPDX-License-Identifier: GPL-3.0-only
#include "cli/cli.hpp"
#include "serve/serve_runner.hpp"

#include "cli/cli_setup.hpp"
#include "cli/models_command.hpp"
#include "cli/probe_command.hpp"
#include "pu/config/agents.hpp"
#include "config/agent_setup.hpp"
#include "pu/core/beast_http_client.hpp"
#include "pu/core/logging.hpp"
#include "pu/core/platform.hpp"
#include "pu/build_config.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/products/product.hpp"
#include "app/runtime_assembler.hpp"

#include "cli/cli_status.hpp"

#include <boost/program_options.hpp>
#include <spdlog/spdlog.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

namespace pu::cli {

namespace po = boost::program_options;

namespace {

std::string OptionOr(const po::variables_map& vm, const char* name, const std::string& fallback) {
  return vm.count(name) ? vm[name].as<std::string>() : fallback;
}

std::optional<std::string> OptionalOption(const po::variables_map& vm, const char* name) {
  if (!vm.count(name)) return std::nullopt;
  return vm[name].as<std::string>();
}

std::optional<std::string> EnvOr(const char* name) {
  const char* value = std::getenv(name);
  if (value == nullptr || *value == '\0') return std::nullopt;
  return std::string(value);
}

// Session-free commands that still borrow Runtime's config and HTTP client.
int DispatchProbe(const std::string& product, const std::string& model,
                  const std::string& prompt, const std::string& out_dir, bool save,
                  bool listing, Runtime& runtime) {
  return WithInitializedRuntime(runtime, [&] {
    cli::ProbeOptions options;
    options.product = product;
    options.model = model;
    options.prompt = prompt;
    options.out_dir = out_dir;
    options.save = save;
    options.listing = listing;
    return cli::RunProbe(options, ReadOnlyModelBinding(product, model, runtime),
                         runtime.Http());
  });
}

int DispatchModels(const std::string& product, const std::string& model,
                   ModelShape shape, const std::string& entry_id, bool verify,
                   Runtime& runtime) {
  return WithInitializedRuntime(runtime, [&] {
    cli::ModelsOptions options;
    options.product = product;
    options.model = model;
    options.shape = shape;
    options.entry_id = entry_id;
    options.verify = verify;
    return cli::RunModels(options, ReadOnlyModelBinding(product, model, runtime),
                          runtime.Http(), runtime.SharedHttp(), runtime.ConfigPath(),
                          runtime.ActiveAgent().name);
  });
}

}  // namespace

int RunCommandLine(int argc, char* argv[]) {
  const CommandLine line = BuildCommandLine();
  const po::options_description& all = line.all;

  po::variables_map vm;
  std::string named_command;
  try {
    const po::parsed_options parsed =
        po::command_line_parser(argc, argv).options(all).positional(line.positional).run();
    po::store(parsed, vm);
    po::notify(vm);

    for (const po::option& option : parsed.options) {
      if (option.string_key == "command" && !option.value.empty()) {
        named_command = option.value.front();
        break;
      }
    }
    if (named_command.empty()) {
      for (const po::option& option : parsed.options) {
        if (option.string_key.empty() && !option.value.empty()) {
          named_command = option.value.front();
          break;
        }
      }
    }
  } catch (const po::error& e) {
    std::cerr << "Error: " << e.what() << "\n\n" << line.HelpFor(named_command) << "\n";
    return status::kUsage;
  }

  if (vm.count("version")) {
    std::cout << "pu " << PU_VERSION << "\n";
    return 0;
  }

  if (vm.count("help")) {
    const std::string named = vm.count("command") ? vm["command"].as<std::string>() : "";
    if (named.empty()) {
      std::cout << pu::cli::TopLevelPage(line) << "\n";
      return 0;
    }
    const std::string hint = line.HintFor(named);
    if (!hint.empty()) std::cout << hint << "\n\n";
    std::cout << line.HelpFor(named) << "\n";
    return 0;
  }

  if (!vm.count("command")) {
    std::cout << pu::cli::TopLevelPage(line) << "\n";
    return 0;
  }

  std::string cmd = vm["command"].as<std::string>();

  const auto usage_error = [&](const std::string& message) -> int {
    std::cerr << "Error: " << message << "\n\n" << line.HelpFor(cmd) << "\n";
    return status::kUsage;
  };

  {
    std::vector<std::string> rejected;
    for (int i = 1; i < argc; ++i) {
      const std::string token = argv[i];
      if (token.size() < 2 || token[0] != '-' || token == "--") continue;
      if (token.rfind("-h", 0) == 0 || token.rfind("--help", 0) == 0) continue;
      const std::string name = token.substr(0, token.find('='));
      const std::size_t first = name.find_first_not_of('-');
      const std::string bare = first == std::string::npos ? std::string() : name.substr(first);
      bool known = line.HelpFor(cmd).find_nothrow(bare, /*approx=*/false) != nullptr ||
                   line.HelpFor(cmd).find_nothrow(name, /*approx=*/false) != nullptr ||
                   line.HelpFor(cmd).find_nothrow(bare, /*approx=*/true) != nullptr;
      if (!known && token.rfind("--", 0) != 0) {
        known = line.HelpFor(cmd).find_nothrow(name, /*approx=*/false) != nullptr;
      }
      if (!known) rejected.push_back(name);
    }
    if (!rejected.empty()) {
      return usage_error(rejected.front() + " is not an option of '" + cmd + "'");
    }
  }

  auto runtime = pu::app::BuildRuntime(pu::Runtime::Options{});

  if (vm.count("directory") > 0) {
    const std::string dir = vm["directory"].as<std::string>();
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
      return usage_error("--directory is not a directory: " + dir);
    }
    runtime->SetWorkspaceRoot(std::filesystem::absolute(dir, ec));
  }

  pu::SetWorkspaceRoot(runtime->WorkspaceRoot());

  const auto asks_nothing_about_the_table = cmd == "check" || cmd == "setup" || cmd == "models" ||
                                            cmd == "probe" || cmd == "sse";
  if (!asks_nothing_about_the_table && pu::platform::StdinIsTerminal() &&
      pu::config::FindConfigPath().empty()) {
    const std::optional<pu::config::SetupChoice> choice =
        pu::cli::RunSetupWizard(runtime->WorkspaceRoot());
    if (!choice) return status::kInterrupted;
    try {
      const std::string written =
          pu::config::WriteSetupConfig(*choice, runtime->WorkspaceRoot().string());
      std::cerr << "\nWrote " << written << "\n\n";
    } catch (const std::exception& e) {
      std::cerr << "Could not write the configuration: " << e.what() << "\n";
      return status::kUsage;
    }
  }

  try {
    if (cmd == "ask") {
      std::string prompt = vm.count("prompt") ? vm["prompt"].as<std::string>() : "";
      if (prompt == "-") prompt.clear();
      if (prompt.empty() && !pu::platform::StdinIsTerminal()) {
        std::ostringstream piped;
        piped << std::cin.rdbuf();
        prompt = piped.str();
        while (!prompt.empty() && (prompt.back() == '\n' || prompt.back() == '\r')) {
          prompt.pop_back();
        }
      }
      if (prompt.empty()) {
        return usage_error("prompt required for ask command");
      }
      std::vector<std::string> attachments;
      for (const char* flag : {"image", "file"}) {
        if (vm.count(flag) == 0) continue;
        for (const std::string& path : vm[flag].as<std::vector<std::string>>()) {
          attachments.push_back(path);
        }
      }
      return pu::cli::RunAsk(prompt, *runtime, vm.count("show-usage") > 0, attachments);
    }

    if (cmd == "delegate") {
      const std::string to = OptionOr(vm, "agent", "");
      if (to.empty()) return usage_error("--agent names the agent to ask");
      if (!vm.count("prompt") || vm["prompt"].as<std::string>().empty()) {
        return usage_error("prompt required for delegate command");
      }
      return pu::cli::RunDelegate(to, vm["prompt"].as<std::string>(), *runtime,
                                  vm.count("show-usage") > 0);
    }

    if (cmd == "chat") {
      std::vector<std::string> first;
      for (const char* flag : {"image", "file"}) {
        if (vm.count(flag) == 0) continue;
        for (const std::string& path : vm[flag].as<std::vector<std::string>>()) {
          first.push_back(path);
        }
      }
      return pu::cli::RunChat(*runtime, first);
    }

    if (cmd == "models") {
      const std::string detail = OptionOr(vm, "detail", "ids");
      pu::cli::ModelShape shape = pu::cli::ModelShape::kIds;
      if (detail == "caps") {
        shape = pu::cli::ModelShape::kCaps;
      } else if (detail == "ids") {
        shape = pu::cli::ModelShape::kIds;
      } else if (detail == "unread") {
        shape = pu::cli::ModelShape::kUnread;
      } else {
        return usage_error("--detail is ids, caps or unread, not '" + detail + "'");
      }
      const std::string entry = OptionOr(vm, "entry", "");
      const std::string describe = OptionOr(vm, "describe", "");
      if (!describe.empty()) {
        if (!entry.empty()) {
          return usage_error("--describe and --entry cannot be used together");
        }
        shape = pu::cli::ModelShape::kDescribe;
        return DispatchModels(OptionOr(vm, "product", ""), describe, shape, "",
                              vm.count("verify") > 0, *runtime);
      }
      if (!entry.empty()) shape = pu::cli::ModelShape::kEntry;
      return DispatchModels(OptionOr(vm, "product", ""), OptionOr(vm, "model", ""), shape,
                            entry, vm.count("verify") > 0, *runtime);
    }

    if (cmd == "agents") {
      return pu::cli::WithInitializedRuntime(*runtime, [&] {
        return pu::cli::RunAgents(*runtime, vm.count("json") > 0);
      });
    }

    if (cmd == "sse") {
      pu::cli::SseOptions options;
      const std::optional<int> refused = pu::cli::ReadSseOptions(
          vm, options, vm.count("command") > 0 ? OptionOr(vm, "prompt", "") : "", "pu sse");
      if (refused.has_value()) return *refused;

      pu::http::BeastHttpClient http;
      return pu::cli::RunSse(options, http);
    }

    if (cmd == "check") {
      return pu::cli::RunCheck(OptionOr(vm, "config", ""), runtime->WorkspaceRoot());
    }

    if (cmd == "setup") {
      if (!pu::IsLoggingInitialized()) {
        const char* level = std::getenv("PU_LOG_LEVEL");
        pu::InitLogging(level ? level : "");
      }
      const std::optional<pu::config::SetupChoice> choice =
          pu::cli::RunSetupWizard(runtime->WorkspaceRoot());
      if (!choice) return 1;
      try {
        const std::string written =
            pu::config::WriteSetupConfig(*choice, runtime->WorkspaceRoot().string());
        spdlog::info("setup wrote {}", written);
        std::cout << "Wrote " << written << "\n";
      } catch (const std::exception& e) {
        spdlog::error("setup could not write the configuration: {}", e.what());
        std::cerr << e.what() << "\n";
        return 1;
      }
      return status::kOk;
    }

    if (cmd == "probe") {
      return DispatchProbe(OptionOr(vm, "product", ""), OptionOr(vm, "model", ""),
                           OptionOr(vm, "prompt", "Say the single word: pong"),
                           OptionOr(vm, "out", "./provider-probes"),
                           vm.count("no-save") == 0, vm.count("listing") > 0, *runtime);
    }

    if (cmd == "serve") {
      const auto listen = pu::config::ResolveListenOptions(
          OptionalOption(vm, "bind"), OptionalOption(vm, "port"), EnvOr("PU_SERVE_BIND"),
          EnvOr("PU_SERVE_PORT"), pu::config::FindServeOptions());
      return pu::serve::RunServer(listen.bind, listen.port, *runtime);
    }

    std::cerr << "Unknown command: " << cmd << "\n\n" << all << "\n";
    return 1;
  } catch (const std::system_error& e) {
    std::cerr << e.what() << '\n';
    return status::kUsage;
  } catch (const std::exception& e) {
    // A failure with no code is a defect, not a condition any caller chose. The five exit
    // statuses are for failures this build names; this one reaches the process unnamed.
    std::cerr << e.what() << '\n';
    return 1;
  }
}

}  // namespace pu::cli
