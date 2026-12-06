// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/program_options.hpp>

#include "pu/core/http_client.hpp"
#include "pu/core/sse_parser.hpp"
#include "pu/tools/models_command.hpp"
#include "pu/tools/probe_command.hpp"
#include "pu/tools/sse_command.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace pu {

class Runtime;

namespace cli {

enum class ExitCode : int {
  kOk = 0,
  kUsage = 1,
  kProvider = 2,
  kSandbox = 3,
  kInterrupted = 4,
};

struct CommandLine {
  boost::program_options::options_description all{"pu options"};
  boost::program_options::options_description global{"Global options"};
  std::map<std::string, boost::program_options::options_description> per_command;
  boost::program_options::positional_options_description positional;

  struct CommandSummary {
    std::string name;
    std::string summary;
    bool developer = false;
    std::string hint;
  };
  std::vector<CommandSummary> commands;

  const boost::program_options::options_description& HelpFor(const std::string& command) const;

  std::string HintFor(const std::string& command) const;
};

CommandLine BuildCommandLine();

std::string TopLevelPage(const CommandLine& line);
int WithInitializedRuntime(Runtime& runtime, const std::function<int()>& body,
                           bool ephemeral = false);

int RunAsk(const std::string& prompt, Runtime& runtime, bool show_usage = false,
           const std::vector<std::string>& attachments = {});
int RunChat(Runtime& runtime, const std::vector<std::string>& attachments = {});
int RunProbe(const std::string& vendor, const std::string& model, const std::string& prompt,
             const std::string& out_dir, bool save, bool listing, Runtime& runtime);
using ModelShape = pu::tools::ModelShape;

model::Endpoint ReadOnlyEndpoint(const std::string& vendor, const std::string& model,
                               Runtime& runtime);

int RunModels(const std::string& vendor, const std::string& model, ModelShape shape,
              const std::string& entry_id, bool verify, Runtime& runtime);
int RunServe(const std::string& bind_address, std::uint16_t port, Runtime& runtime);
int RunCheck(const std::string& config_path, const std::filesystem::path& workspace);

int RunDelegate(const std::string& agent, const std::string& prompt, Runtime& runtime,
                bool show_usage);
int RunAgents(Runtime& runtime, bool as_json);

using SseFormat = pu::tools::SseFormat;
using SseOptions = pu::tools::SseOptions;

int RunSse(const SseOptions& options, http::HttpClient& http);

std::string FormatSseEvent(const core::SseEvent& event, const SseOptions& options);

int RunCommandLine(int argc, char* argv[]);

}  // namespace cli
}  // namespace pu
