// SPDX-License-Identifier: GPL-3.0-only
#include "pu/app/cli.hpp"

#include "pu/app/setup.hpp"
#include "pu/config/agents.hpp"
#include "pu/config/setup.hpp"
#include "pu/core/logging.hpp"
#include "pu/core/platform.hpp"
#include "pu/build_config.hpp"
#include "pu/model/gateway.hpp"
#include "pu/runtime/runtime.hpp"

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

// Which command the line named, and what it does. `main.cpp` holds only what must happen
// before any command runs: the signal handler and the gateway table.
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

}  // namespace

int RunCommandLine(int argc, char* argv[]) {
  const CommandLine line = BuildCommandLine();
  const po::options_description& all = line.all;

  po::variables_map vm;
  // Named so a failure can show that command's page rather than the whole line.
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
    // An unmatched positional is reported as an argument with no name; its value is still
    // the command.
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
    return 1;
  }

  if (vm.count("version")) {
    std::cout << "pu " << PU_VERSION << "\n";
    return 0;
  }

  if (vm.count("help")) {
    // The command list first: a reader who does not yet know which page to ask for is the one
    // `--help` is for.
    const std::string named = vm.count("command") ? vm["command"].as<std::string>() : "";
    if (named.empty()) {
      std::cout << pu::cli::TopLevelPage(line) << "\n";
      return 0;
    }
    // The how-this-differs-from-its-neighbour note goes above the flags: the reader has already
    // made the choice, and a choice made wrongly is what it prevents.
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

  // Every usage error is answered with the page for the command it is about; one of them
  // printing a different frame would read as a different kind of failure.
  const auto usage_error = [&](const std::string& message) -> int {
    std::cerr << "Error: " << message << "\n\n" << line.HelpFor(cmd) << "\n";
    return static_cast<int>(pu::cli::ExitCode::kUsage);
  };

  // The parser had to accept every name to learn which command was typed; each flag is now
  // held against that command's page, so another command's option or a typo is caught before
  // a turn runs. Only flags: asking boost to judge the whole line again would call the prompt
  // one.
  {
    std::vector<std::string> rejected;
    for (int i = 1; i < argc; ++i) {
      const std::string token = argv[i];
      if (token.size() < 2 || token[0] != '-' || token == "--") continue;
      if (token.rfind("-h", 0) == 0 || token.rfind("--help", 0) == 0) continue;
      // `--name` or `--name=value`, and the page knows the name it abbreviates.
      const std::string name = token.substr(0, token.find('='));
      // A page's options are named without the leading dashes, and a hyphen inside the name
      // is part of it: only the leading run is removed.
      const std::size_t first = name.find_first_not_of('-');
      const std::string bare = first == std::string::npos ? std::string() : name.substr(first);
      // `find_nothrow` knows the long name only, so `-C` (reaching here as `C`) needs the
      // page's own spelling.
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

  pu::Runtime runtime;

  // Before any command reads anything: `-C` is the one directory the run is about. Applying it
  // later would leave a command that had already read the current directory.
  if (vm.count("directory") > 0) {
    const std::string dir = vm["directory"].as<std::string>();
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
      return usage_error("--directory is not a directory: " + dir);
    }
    runtime.SetWorkspaceRoot(std::filesystem::absolute(dir, ec));
  }

  // The wizard and the logger both resolve relative paths, so they need the root first.
  pu::SetWorkspaceRoot(runtime.WorkspaceRoot());

  // No agents.json means nothing to answer a turn with, and the wizard must run before the
  // command so it then runs unchanged against a file that exists. Only with a terminal to
  // answer it, and never for `setup`, which is the explicit way to ask. See
  // docs/configuration.md#first-run.
  const auto asks_nothing_about_the_table = cmd == "check" || cmd == "setup" || cmd == "models" ||
                                            cmd == "probe" || cmd == "sse";
  if (!asks_nothing_about_the_table && pu::platform::StdinIsTerminal() &&
      pu::config::FindConfigPath().empty()) {
    const std::optional<pu::config::SetupChoice> choice =
        pu::cli::RunSetupWizard(runtime.WorkspaceRoot());
    // Leaving at a question is reported as itself: the loader's "Configuration file not found"
    // would send the reader looking for the file the wizard just offered to write.
    if (!choice) return static_cast<int>(pu::cli::ExitCode::kInterrupted);
    try {
      const std::string written =
          pu::config::WriteSetupConfig(*choice, runtime.WorkspaceRoot().string());
      std::cerr << "\nWrote " << written << "\n\n";
    } catch (const std::exception& e) {
      std::cerr << "Could not write the configuration: " << e.what() << "\n";
      return 1;
    }
  }

  try {
    if (cmd == "ask") {
      // A prompt may arrive as a word, a pipe, or a `-` naming the pipe. argv is a bad place
      // for a paragraph: a quoted heredoc loses its quotes, and both failures look like the
      // model answering badly rather than the prompt arriving wrong.
      std::string prompt = vm.count("prompt") ? vm["prompt"].as<std::string>() : "";
      // Before the empty check: `pu ask -` is a prompt that is empty until it is read.
      if (prompt == "-") prompt.clear();
      if (prompt.empty() && !pu::platform::StdinIsTerminal()) {
        std::ostringstream piped;
        piped << std::cin.rdbuf();
        prompt = piped.str();
        // The trailing newline belongs to the writer, not to the question.
        while (!prompt.empty() && (prompt.back() == '\n' || prompt.back() == '\r')) {
          prompt.pop_back();
        }
      }
      // A turn with no words would add a question the store cannot answer.
      if (prompt.empty()) {
        return usage_error("prompt required for ask command");
      }
      // A picture and a file are the same thing to the runtime; two flags so the line reads
      // as what the turn is about.
      std::vector<std::string> attachments;
      for (const char* flag : {"image", "file"}) {
        if (vm.count(flag) == 0) continue;
        for (const std::string& path : vm[flag].as<std::vector<std::string>>()) {
          attachments.push_back(path);
        }
      }
      return pu::cli::RunAsk(OptionOr(vm, "agent", ""), prompt, runtime,
                             vm.count("show-usage") > 0, attachments);
    }

    if (cmd == "delegate") {
      // The same path a model takes when it hands a turn on, offered by hand, so reproducing
      // a delegation does not mean reading a log and guessing.
      const std::string to = OptionOr(vm, "agent", "");
      if (to.empty()) return usage_error("--agent names the agent to ask");
      if (!vm.count("prompt") || vm["prompt"].as<std::string>().empty()) {
        return usage_error("prompt required for delegate command");
      }
      return pu::cli::RunDelegate(to, vm["prompt"].as<std::string>(), runtime,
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
      return pu::cli::RunChat(OptionOr(vm, "agent", ""), runtime, first);
    }

    if (cmd == "models") {
      // One answer at three depths. `--detail` is a single choice so two cannot be asked for
      // at once; `--verify` is separate because it is the only one that contacts a provider.
      const std::string detail = OptionOr(vm, "detail", "ids");
      pu::cli::ModelShape shape = pu::cli::ModelShape::kIds;
      if (detail == "caps") {
        shape = pu::cli::ModelShape::kCaps;
      } else if (detail == "ids") {
        shape = pu::cli::ModelShape::kIds;
      } else {
        return usage_error("--detail is ids or caps, not '" + detail + "'");
      }
      const std::string entry = OptionOr(vm, "entry", "");
      if (!entry.empty()) shape = pu::cli::ModelShape::kEntry;
      return pu::cli::RunModels(OptionOr(vm, "agent", ""), OptionOr(vm, "gateway", ""),
                               OptionOr(vm, "model", ""), shape, entry, vm.count("verify") > 0,
                               runtime);
    }

    if (cmd == "agents") {
      return pu::cli::WithInitializedRuntime(OptionOr(vm, "agent", ""), runtime, [&] {
        return pu::cli::RunAgents(runtime, vm.count("json") > 0);
      });
    }

    if (cmd == "sse") {
      pu::cli::SseOptions options;
      // The URL is positional or named, so a caller reading a feed types it once.
      options.url = OptionOr(vm, "url", vm.count("command") > 0 ? OptionOr(vm, "prompt", "") : "");
      if (options.url.empty()) {
        return usage_error("no URL to read");
      }
      if (vm.count("header") > 0) {
        options.headers = vm["header"].as<std::vector<std::string>>();
      }
      if (vm.count("body") > 0) {
        const std::string given = vm["body"].as<std::string>();
        if (given == "-") {
          std::ostringstream body;
          body << std::cin.rdbuf();
          options.body = body.str();
        } else {
          options.body = given;
        }
      }
      options.method = vm.count("post") > 0 ? pu::http::HttpMethod::kPost
                                            : pu::http::HttpMethod::kGet;
      const std::string format = OptionOr(vm, "format", "text");
      if (format == "json") {
        options.format = pu::cli::SseFormat::kJson;
      } else if (format == "raw") {
        options.format = pu::cli::SseFormat::kRaw;
      } else if (format != "text") {
        return usage_error("--format is text, json or raw, not '" + format + "'");
      }
      options.quiet = vm.count("quiet") > 0;

      return pu::cli::WithInitializedRuntime("", runtime,
                                             [&] { return pu::cli::RunSse(options, runtime.Http()); });
    }

    if (cmd == "check") {
      // Only `check`'s own job: read agents.json and say what it resolves to. The listing
      // questions belong to `models`, which reads the listing.
      return pu::cli::RunCheck(OptionOr(vm, "config", ""), runtime.WorkspaceRoot());
    }

    if (cmd == "setup") {
      // The first-run questions asked again on purpose; nothing is opened and no turn is sent.
      // Logging starts first even though no turn follows: why a file was refused is a log line,
      // and this was otherwise the only run that left nothing behind.
      if (!pu::IsLoggingInitialized()) {
        const char* level = std::getenv("PU_LOG_LEVEL");
        pu::InitLogging(level ? level : "");
      }
      const std::optional<pu::config::SetupChoice> choice =
          pu::cli::RunSetupWizard(runtime.WorkspaceRoot());
      if (!choice) return 1;
      try {
        const std::string written =
            pu::config::WriteSetupConfig(*choice, runtime.WorkspaceRoot().string());
        spdlog::info("setup wrote {}", written);
        std::cout << "Wrote " << written << "\n";
      } catch (const std::exception& e) {
        spdlog::error("setup could not write the configuration: {}", e.what());
        std::cerr << e.what() << "\n";
        return 1;
      }
      return static_cast<int>(pu::cli::ExitCode::kOk);
    }

    if (cmd == "probe") {
      return pu::cli::RunProbe(OptionOr(vm, "agent", ""), OptionOr(vm, "gateway", ""),
                               OptionOr(vm, "model", ""),
                               OptionOr(vm, "prompt", "Say the single word: pong"),
                               OptionOr(vm, "out", "./provider-probes"), vm.count("no-save") == 0,
                               vm.count("listing") > 0, runtime);
    }

    if (cmd == "serve") {
      const auto listen = pu::config::ResolveListenOptions(
          OptionalOption(vm, "bind"), OptionalOption(vm, "port"), EnvOr("PU_SERVE_BIND"),
          EnvOr("PU_SERVE_PORT"), pu::config::FindServeOptions());
      return pu::cli::RunServe(listen.bind, listen.port, runtime);
    }

    std::cerr << "Unknown command: " << cmd << "\n\n" << all << "\n";
    return 1;
  } catch (const std::exception& e) {
    std::cerr << "Fatal error: " << e.what() << '\n';
    return 1;
  }
}

}  // namespace pu::cli
