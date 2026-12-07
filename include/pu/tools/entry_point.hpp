// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <boost/program_options.hpp>

#include <exception>
#include <optional>
#include <iostream>
#include <string>
#include <utility>

#include "pu/error/errc.hpp"
#include "pu/error/classify.hpp"
#include "pu/error/map.hpp"
#include "pu/error/exit_code.hpp"

namespace pu::tools {

enum class BareInvocation {
  kPrintHelp,
  kRun,
};

namespace detail {

template <typename Body>
int RunAndClassify(Body&& body) {
  try {
    return body();
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    // The status a command exits with comes from the failure, not from which boundary it
    // reached. A provider that could not be reached is 2 wherever it was raised.
    return static_cast<int>(exit_code_for(FailsWith(e)));
  }
}
}  // namespace detail

template <typename Extend, typename Body>
int RunEntryPoint(int argc, char** argv, const boost::program_options::options_description& options,
                  BareInvocation bare, Extend&& extend, Body&& body,
                  const boost::program_options::positional_options_description& positional = {}) {
  namespace po = boost::program_options;

  po::variables_map vm;
  try {
    po::command_line_parser parser(argc, argv);
    parser.options(options);
    parser.positional(positional);
    po::store(parser.run(), vm);
    po::notify(vm);
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return static_cast<int>(ExitCode::kUsage);
  }

  if (vm.count("help") > 0) {
    std::cout << options << "\n";
    return static_cast<int>(ExitCode::kOk);
  }

  if (argc <= 1 && bare == BareInvocation::kPrintHelp) {
    std::cout << options << "\n";
    return static_cast<int>(ExitCode::kOk);
  }

  if (auto stopped = extend(vm); stopped.has_value()) return *stopped;

  return detail::RunAndClassify([&] { return body(vm); });
}

}  // namespace pu::tools
