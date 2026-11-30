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

// Which command the line named, and what that command does. `main.cpp` holds the two things
// that must happen before a command can run at all — the signal handler and the gateway
// table — and nothing else; everything a reader would call "the CLI" is here.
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
  // Where the subcommand's name is, so a failure can show that command's page: a flag that
  // belongs to `models` is not a mistake on the `ask` page, and printing the whole line for
  // every error is how a reader learns nothing about the command they typed.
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
    // The positional was never matched, so the parser reported it as an argument with no
    // name. Its value is still the command the rest of the line is about.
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
    // `pu models --help` is a question about models, and `pu --help` about the line. The
    // command list comes first: a reader who does not yet know which page to ask for is
    // the one `--help` is for, and the flags below only answer a question they have not
    // reached yet.
    const std::string named = vm.count("command") ? vm["command"].as<std::string>() : "";
    if (named.empty()) {
      std::cout << pu::cli::TopLevelPage(line) << "\n";
      return 0;
    }
    // A note about how this command differs from its nearest neighbour belongs to its page,
    // above the flags: someone reading the page has already paid for the choice, and a
    // choice taken wrongly is the thing the note prevents.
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

  // A mistake in the invocation is answered with the page for the command it is about: the
  // reader is on that page already, and the flags below the message are how it is corrected.
  // Written once because every usage error is that shape, and one of them printing a
  // different frame would read as a different kind of failure.
  const auto usage_error = [&](const std::string& message) -> int {
    std::cerr << "Error: " << message << "\n\n" << line.HelpFor(cmd) << "\n";
    return static_cast<int>(pu::cli::ExitCode::kUsage);
  };

  // The parser had to accept every name to learn which command was typed; now that it is
  // known, each flag in it is held against the page for it. A flag that belongs to another
  // command is what it always was — an option this one does not have — and a typo is caught
  // before a turn runs rather than silently ignored.
  //
  // Only flags are checked, and only the ones `all` accepted: a positional value is not an
  // option, and asking boost to judge the whole line again would call the prompt one.
  {
    std::vector<std::string> rejected;
    for (int i = 1; i < argc; ++i) {
      const std::string token = argv[i];
      if (token.size() < 2 || token[0] != '-' || token == "--") continue;
      if (token.rfind("-h", 0) == 0 || token.rfind("--help", 0) == 0) continue;
      // `--name` or `--name=value`, and the page knows the name it abbreviates.
      const std::string name = token.substr(0, token.find('='));
      // What an option calls itself is its name without the leading dashes: `--show-usage`
      // is declared `show-usage`, `-h` as `help`. Stopping at a hyphen inside the name would
      // refuse every flag that has one, so only the leading run is removed.
      const std::size_t first = name.find_first_not_of('-');
      const std::string bare = first == std::string::npos ? std::string() : name.substr(first);
      // A page answers for both spellings of its own options, and `find_nothrow` only knows
      // the long one. `-C` reaches here as `C`, which no long name matches, so a one-letter
      // token is held against the page as it was written instead.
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

  // Before any command reads or writes anything: `-C` is the one directory the run is about,
  // and every path below it — the agents table, the session, the sandbox — resolves from here.
  // Applying it later would leave a command that had already read the current directory, which
  // is the split this option exists to remove.
  if (vm.count("directory") > 0) {
    const std::string dir = vm["directory"].as<std::string>();
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
      return usage_error("--directory is not a directory: " + dir);
    }
    runtime.SetWorkspaceRoot(std::filesystem::absolute(dir, ec));
  }

  // As soon as there is a root, tell the two readers that resolve relative paths. The wizard
  // below asks whether a configuration already exists, and it has to ask about the directory
  // this run is about; a logger this run starts has to write there too.
  pu::SetWorkspaceRoot(runtime.WorkspaceRoot());

  // A workspace with no agents.json has nothing to answer a turn with, and the file it needs
  // is the one thing `pu` cannot guess. The wizard runs before the command does, so the
  // command that asked for it then runs exactly as it always did against the file that now
  // exists -- one path, not a special case threaded through every command.
  //
  // Only where there is a reader to answer. A run with no terminal -- a script, a pipe, CI --
  // cannot be asked anything, and blocking there would turn a clear "no configuration" error
  // into a hang. `setup` itself is left alone: it is the explicit way to ask for these
  // questions again, and it reports its own missing file. The question is asked about this
  // run's root, because that is the directory the answer will be written into.
  const auto asks_nothing_about_the_table = cmd == "check" || cmd == "setup" || cmd == "models" ||
                                            cmd == "probe" || cmd == "sse";
  if (!asks_nothing_about_the_table && pu::platform::StdinIsTerminal() &&
      pu::config::FindConfigPath().empty()) {
    const std::optional<pu::config::SetupChoice> choice =
        pu::cli::RunSetupWizard(runtime.WorkspaceRoot());
    // No answer means the reader left at one of the questions. Answering that with the
    // loader's "Configuration file not found" would send them looking for the file the
    // wizard had just offered to write, so the leaving is reported as itself and the
    // command does not run. What is left is the wizard's own last line, which already said
    // what was missing.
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
      // A prompt may arrive three ways, and they are the same question. As a word on the line,
      // as a pipe (`echo hi | pu ask`, `pu ask < task.md`), or as a `-` that names the pipe.
      // The pipe matters because argv is a bad place for a paragraph: a quoted heredoc loses
      // its quotes and a long file runs into the line limit, and both failures look like the
      // model answering badly rather than the prompt arriving wrong.
      std::string prompt = vm.count("prompt") ? vm["prompt"].as<std::string>() : "";
      // `-` is the pipe spelled out. Before the empty check, because `pu ask -` is a prompt
      // that happens to be empty until it is read, not a missing one.
      if (prompt == "-") prompt.clear();
      if (prompt.empty() && !pu::platform::StdinIsTerminal()) {
        std::ostringstream piped;
        piped << std::cin.rdbuf();
        prompt = piped.str();
        // The newline that ends the file is the writer's, not the question's; a trailing
        // blank line would become part of what the model is asked.
        while (!prompt.empty() && (prompt.back() == '\n' || prompt.back() == '\r')) {
          prompt.pop_back();
        }
      }
      // An empty prompt is a mistake in the invocation, not a turn to send: the store would
      // gain a question with no words and the provider a request for nothing.
      if (prompt.empty()) {
        return usage_error("prompt required for ask command");
      }
      // A picture and a file are the same thing to the runtime; the two flags exist so the
      // command line reads as what the turn is about.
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
      // The same path a model takes when it hands a turn to another agent, offered by hand:
      // without it, the only way to reproduce a delegation is to read a log and guess.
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
      // One command, three depths of the same answer. `--detail` is a single choice so two of
      // them cannot be asked for at once; `--verify` is a separate flag because it is the only
      // one that contacts a provider.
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
      // The URL is positional or named; a caller reading a feed writes it once and types the
      // rest as flags.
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
      // Only `check`'s own job is left here: read agents.json and say what it resolves to.
      // The two listing questions moved back to `models`, whose listing they read.
      return pu::cli::RunCheck(OptionOr(vm, "config", ""), runtime.WorkspaceRoot());
    }

    if (cmd == "setup") {
      // The same questions a first run is asked, asked again on purpose. Nothing is opened
      // and no turn is sent: the only thing this command produces is the file.
      //
      // The logger is started first even though no turn follows, because the one thing worth
      // being able to read afterwards is why a file was refused or where it was written, and
      // that is a log line rather than something a reader is expected to have copied off the
      // screen. A setup that skipped logging was the only run that left nothing behind.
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
