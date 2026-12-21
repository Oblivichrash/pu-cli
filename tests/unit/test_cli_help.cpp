// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/program_options.hpp>

#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

#include "pu/cli/cli.hpp"

namespace po = boost::program_options;

namespace {

std::vector<std::string> OptionNames(const po::options_description& page) {
  std::ostringstream printed;
  printed << page;
  std::vector<std::string> names;
  std::istringstream lines(printed.str());
  std::string line;
  while (std::getline(lines, line)) {
    const std::size_t open = line.find("--");
    if (open == std::string::npos) continue;
    const std::size_t end = line.find_first_of(" =", open + 2);
    names.push_back(line.substr(open + 2, end - (open + 2)));
  }
  return names;
}

bool Names(const po::options_description& page, const std::string& name) {
  const std::vector<std::string> names = OptionNames(page);
  return std::find(names.begin(), names.end(), name) != names.end();
}

}  // namespace

TEST_CASE("A subcommand's page names that command's flags", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();

  REQUIRE(Names(line.HelpFor("models"), "verify"));
  REQUIRE(Names(line.HelpFor("models"), "entry"));
  REQUIRE(Names(line.HelpFor("models"), "detail"));
  REQUIRE_FALSE(Names(line.HelpFor("check"), "entry"));
  REQUIRE_FALSE(Names(line.HelpFor("check"), "caps"));
  REQUIRE_FALSE(Names(line.HelpFor("check"), "agent"));
  REQUIRE_FALSE(Names(line.HelpFor("ask"), "verify"));
  REQUIRE_FALSE(Names(line.HelpFor("ask"), "entry"));

  REQUIRE(Names(line.HelpFor("serve"), "bind"));
  REQUIRE(Names(line.HelpFor("serve"), "port"));
  REQUIRE_FALSE(Names(line.HelpFor("serve"), "address"));
  REQUIRE_FALSE(Names(line.HelpFor("models"), "bind"));

  REQUIRE(Names(line.HelpFor("check"), "config"));
  REQUIRE_FALSE(Names(line.HelpFor("chat"), "config"));

  REQUIRE(Names(line.HelpFor("delegate"), "agent"));
  REQUIRE(Names(line.HelpFor("delegate"), "prompt"));
  REQUIRE(Names(line.HelpFor("delegate"), "show-usage"));
  REQUIRE_FALSE(Names(line.HelpFor("delegate"), "config"));
  REQUIRE_FALSE(Names(line.HelpFor("delegate"), "verify"));
  REQUIRE_FALSE(Names(line.HelpFor("chat"), "show-usage"));

  for (const char* command : {"ask", "chat", "delegate", "models", "probe", "check", "serve"}) {
    INFO(command);
    const po::options_description& page = line.HelpFor(command);
    REQUIRE(Names(page, "help"));
    REQUIRE(Names(page, "version"));
    REQUIRE_FALSE(Names(page, "command"));
  }
}

TEST_CASE("An option every page shares is declared once", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();

  REQUIRE(Names(line.HelpFor("ask"), "directory"));
  REQUIRE(Names(line.HelpFor("models"), "directory"));

  for (const char* command : {"ask", "chat", "models", "probe", "check", "serve"}) {
    INFO(command);
    REQUIRE_FALSE(Names(line.HelpFor(command), "agent"));
  }
}

TEST_CASE("A command this build does not have gets the whole line", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();
  REQUIRE(&line.HelpFor("no-such-command") == &line.all);
}

TEST_CASE("The commands named without one are the commands this build has", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();

  std::vector<std::string> listed;
  for (const auto& command : line.commands) listed.push_back(command.name);

  std::vector<std::string> described;
  for (const auto& [name, page] : line.per_command) described.push_back(name);

  REQUIRE(listed == described);
}

TEST_CASE("The list says what each command answers", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();
  const std::string printed = pu::cli::TopLevelPage(line);

  std::size_t visible = 0;
  for (const auto& command : line.commands) {
    REQUIRE_FALSE(command.summary.empty());
    const std::size_t at = printed.find("  " + command.name);
    if (command.developer) {
      REQUIRE(at == std::string::npos);
      continue;
    }
    REQUIRE(at != std::string::npos);
    REQUIRE(printed.find(command.summary, at) != std::string::npos);
    ++visible;
  }
  REQUIRE(visible == line.commands.size() - 1);
}

TEST_CASE("The agents page says what --json prints", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();
  const po::options_description& page = line.HelpFor("agents");

  REQUIRE(Names(page, "json"));

  std::ostringstream printed;
  printed << page;
  REQUIRE(printed.str().find("JSON") != std::string::npos);
}

TEST_CASE("A hint belongs to its command's page and nowhere else", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();

  REQUIRE_FALSE(line.HintFor("probe").empty());
  REQUIRE_FALSE(line.HintFor("sse").empty());
  REQUIRE(line.HintFor("probe").find("agents.json") != std::string::npos);
  REQUIRE(line.HintFor("sse").find("agents.json") != std::string::npos);

  REQUIRE_FALSE(line.HintFor("delegate").empty());
  REQUIRE(line.HintFor("delegate").find("pu ask") != std::string::npos);

  std::size_t hinted = 0;
  for (const auto& command : line.commands) {
    if (!line.HintFor(command.name).empty()) ++hinted;
  }
  REQUIRE(hinted == 3);

  const std::string printed = pu::cli::TopLevelPage(line);
  for (const auto& command : line.commands) {
    const std::string hint = line.HintFor(command.name);
    if (hint.empty()) continue;
    REQUIRE(printed.find(hint) == std::string::npos);
  }

  REQUIRE(line.HintFor("").empty());
  REQUIRE(line.HintFor("definitely-not-a-command").empty());
}

TEST_CASE("The page with no command names only what every command answers", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();

  REQUIRE(Names(line.global, "help"));
  REQUIRE(Names(line.global, "version"));
  REQUIRE(Names(line.global, "directory"));

  for (const char* own : {"bind", "port", "verify", "entry", "header", "body", "prompt",
                          "config", "agent", "show-usage", "listing", "out"}) {
    INFO(own);
    REQUIRE_FALSE(Names(line.global, own));
  }

  REQUIRE_FALSE(Names(line.global, "command"));

  REQUIRE(line.global.options().size() < line.all.options().size() / 2);
}

TEST_CASE("The top-level page is one string, not two a caller joins", "[options]") {
  const pu::cli::CommandLine line = pu::cli::BuildCommandLine();
  const std::string printed = pu::cli::TopLevelPage(line);

  const std::size_t commands_at = printed.find("commands:");
  const std::size_t first_command = printed.find("  " + line.commands.front().name);
  const std::size_t flags_at = printed.find("show help message");
  REQUIRE(commands_at != std::string::npos);
  REQUIRE(first_command != std::string::npos);
  REQUIRE(flags_at != std::string::npos);
  REQUIRE(commands_at < first_command);
  REQUIRE(first_command < flags_at);

  for (const auto& option : line.global.options()) {
    INFO(option->long_name());
    REQUIRE(printed.find(option->long_name()) != std::string::npos);
  }
  REQUIRE(printed.find("--bind") == std::string::npos);
}

