// SPDX-License-Identifier: GPL-3.0-only


#include "pu/tools/sse_command.hpp"

#include <boost/program_options.hpp>

#include <iostream>
#include <optional>
#include <sstream>
#include <string>

#include "pu/core/beast_http_client.hpp"
#include "pu/tools/entry_point.hpp"

namespace po = boost::program_options;

namespace {

using pu::ExitCode;
using pu::tools::SseFormat;
using pu::tools::SseOptions;

po::options_description Options() {
  po::options_description options{"pu-sse options"};
  for (const pu::tools::OptionSpec& spec : pu::tools::SseOptionSpecs()) {
    pu::tools::Declare(options, spec);
  }
  options.add_options()("help,h", "print this page");
  return options;
}

}  // namespace

int main(int argc, char** argv) {
  SseOptions sse;

  po::positional_options_description positional;
  positional.add("url", 1);

  return pu::tools::RunEntryPoint(
      argc, argv, Options(), pu::tools::BareInvocation::kRun,
      [&sse](const po::variables_map& vm) -> std::optional<int> {
        return pu::tools::ReadSseOptions(vm, sse, "", "pu-sse");
      },
      [&sse](const po::variables_map&) {
        pu::http::BeastHttpClient http;
        return static_cast<int>(pu::tools::RunSse(sse, http));
      },
      positional);
}
