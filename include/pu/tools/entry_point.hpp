// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <boost/program_options.hpp>

#include <exception>
#include <optional>
#include <iostream>
#include <string>
#include <utility>

#include "pu/core/errors.hpp"
#include "pu/core/text.hpp"
#include "pu/core/exit_code.hpp"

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
  } catch (const pu::HttpError& e) {
    std::cerr << pu::text::ReadableError(e.what()) << "\n";
    return static_cast<int>(ExitCode::kProvider);
  } catch (const std::exception& e) {
    std::cerr << pu::text::ReadableError(e.what()) << "\n";
    return static_cast<int>(ExitCode::kUsage);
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
    std::cerr << pu::text::ReadableError(e.what()) << "\n";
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
