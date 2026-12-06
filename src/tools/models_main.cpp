// SPDX-License-Identifier: GPL-3.0-only


#include "pu/tools/models_command.hpp"

#include <boost/program_options.hpp>

#include <iostream>
#include <memory>
#include <optional>
#include <string>

#include "pu/config/agents.hpp"
#include "pu/config/endpoint_from_agent.hpp"
#include "pu/core/beast_http_client.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/tools/entry_point.hpp"

namespace po = boost::program_options;

namespace {

using pu::tools::AgentsSource;
using pu::tools::ExitCode;
using pu::tools::ModelsOptions;
using pu::tools::ModelShape;

po::options_description Options() {
  po::options_description options{"pu-models options"};
  options.add_options()
      ("agent,a", po::value<std::string>(), "the agent whose endpoint to read (default: default_agent)")
      ("vendor,g", po::value<std::string>(), "read this vendor's own address and key instead")
      ("model,m", po::value<std::string>(), "the model to report with --vendor")
      ("detail", po::value<std::string>()->default_value("ids"),
       "ids for what you can pick, caps for the columns that decide a choice")
      ("entry,e", po::value<std::string>(),
       "print an agents.json entry for this model id, ready to paste")
      ("verify", "ask each listed model for one token and report what answered")
      ("config,c", po::value<std::string>(),
       "agents.json to read (default: ./.pu/agents.json, then ~/.pu/)")
      ("help,h", "print this page");
  return options;
}

pu::model::Endpoint EndpointFor(const ModelsOptions& options, const std::string& config_path,
                              const std::string& agent_name) {
  return pu::config::EndpointFromAgent(options.vendor, options.model, agent_name, config_path);
}

}  // namespace

int main(int argc, char** argv) {
  ModelsOptions models;

  return pu::tools::RunEntryPoint(
      argc, argv, Options(), pu::tools::BareInvocation::kPrintHelp,
      [&models](const po::variables_map& vm) -> std::optional<int> {
        if (vm.count("vendor") > 0) models.vendor = vm["vendor"].as<std::string>();
        if (vm.count("model") > 0) models.model = vm["model"].as<std::string>();
        models.verify = vm.count("verify") > 0;

        const std::string detail = vm["detail"].as<std::string>();
        if (detail == "caps") {
          models.shape = ModelShape::kCaps;
        } else if (detail == "ids") {
          models.shape = ModelShape::kIds;
        } else {
          std::cerr << "--detail is ids or caps, not '" << detail << "'\n";
          return static_cast<int>(ExitCode::kUsage);
        }
        if (vm.count("entry") > 0) {
          models.entry_id = vm["entry"].as<std::string>();
          models.shape = ModelShape::kEntry;
        }
        return std::nullopt;
      },
      [&models](const po::variables_map& vm) {
        const std::string config_path = vm.count("config") > 0 ? vm["config"].as<std::string>()
                                                               : pu::config::FindConfigPath();
        const pu::config::AgentEntry table = pu::config::LoadAgentConfig(config_path);
        const std::string agent_name =
            vm.count("agent") > 0 ? vm["agent"].as<std::string>() : table.name;

        const pu::model::Endpoint endpoint = EndpointFor(models, config_path, agent_name);
        auto http = std::make_shared<pu::http::BeastHttpClient>();

        std::optional<AgentsSource> agents;
        if (models.shape == ModelShape::kEntry) {
          agents = pu::tools::ReadAgentsSource(config_path, agent_name);
        }

        return static_cast<int>(pu::tools::RunModels(models, endpoint, *http, http, agents));
      });
}
