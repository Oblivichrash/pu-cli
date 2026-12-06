// SPDX-License-Identifier: GPL-3.0-only


#include "pu/tools/probe_command.hpp"

#include <boost/program_options.hpp>

#include <optional>
#include <string>

#include "pu/config/agents.hpp"
#include "pu/config/endpoint_from_agent.hpp"
#include "pu/core/beast_http_client.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/tools/entry_point.hpp"

namespace po = boost::program_options;

namespace {

using pu::tools::ExitCode;
using pu::tools::ProbeOptions;

po::options_description Options() {
  po::options_description options{"pu-probe options"};
  options.add_options()
      ("vendor", po::value<std::string>(),
       "the vendor to read, as named in the agent table")
      ("model", po::value<std::string>(), "the model to ask; required unless --listing")
      ("prompt,p", po::value<std::string>()->default_value("say hi"),
       "the single prompt to send")
      ("agent", po::value<std::string>(), "the agent whose keys and vendor to use")
      ("out-dir", po::value<std::string>()->default_value("probe"),
       "where to write the raw stream")
      ("save", "keep the raw stream, not just the report")
      ("listing", "read the model catalogue instead of sending a prompt")
      ("help,h", "print this page");
  return options;
}

pu::model::Endpoint EndpointFor(const ProbeOptions& options) {
  return pu::config::EndpointFromAgent(options.vendor, options.model, options.agent,
                                      pu::config::FindConfigPath());
}

}  // namespace

int main(int argc, char** argv) {
  return pu::tools::RunEntryPoint(
      argc, argv, Options(), pu::tools::BareInvocation::kPrintHelp,
      [](const po::variables_map&) -> std::optional<int> { return std::nullopt; },
      [](const po::variables_map& vm) {
        ProbeOptions probe;
        if (vm.count("vendor") > 0) probe.vendor = vm["vendor"].as<std::string>();
        if (vm.count("model") > 0) probe.model = vm["model"].as<std::string>();
        if (vm.count("agent") > 0) probe.agent = vm["agent"].as<std::string>();
        probe.prompt = vm["prompt"].as<std::string>();
        probe.out_dir = vm["out-dir"].as<std::string>();
        probe.save = vm.count("save") > 0;
        probe.listing = vm.count("listing") > 0;

        const pu::model::Endpoint endpoint = EndpointFor(probe);
        pu::http::BeastHttpClient http;
        return static_cast<int>(pu::tools::RunProbe(probe, endpoint, http));
      });
}
