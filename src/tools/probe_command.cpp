// SPDX-License-Identifier: GPL-3.0-only

#include "pu/tools/probe_command.hpp"

#include <filesystem>
#include <iostream>
#include <optional>

#include "pu/core/text.hpp"
#include "pu/llm/field_capture.hpp"

namespace pu::tools {

ExitCode RunProbe(const ProbeOptions& options, const model::Endpoint& endpoint,
                  http::HttpClient& http) {
  if (!options.listing && endpoint.model.empty()) {
    std::cerr << "a probe needs a model: pass --model, or --listing to read the catalogue\n";
    return ExitCode::kUsage;
  }

  if (options.listing) {
    const llm::ListingReport report = llm::ProbeListing(endpoint, http);
    std::cout << "\n" << llm::FormatListingReport(report) << "\n";
    return report.Succeeded() ? ExitCode::kOk : ExitCode::kProvider;
  }

  std::optional<std::string> raw_path;
  if (options.save) {
    std::error_code ec;
    std::filesystem::create_directories(options.out_dir, ec);
    if (ec) {
      std::cerr << "cannot create " << options.out_dir << ": " << ec.message() << "\n";
      return ExitCode::kUsage;
    }
    raw_path = (std::filesystem::path(options.out_dir) /
                (std::string(model::VendorName(endpoint.vendor)) + ".raw"))
                   .string();
    std::cout << "raw stream: " << *raw_path << "\n";
  }

  const std::string prompt = options.prompt.empty() ? "say hi" : options.prompt;
  const llm::FieldCapture report = llm::CaptureFields(endpoint, http, prompt, raw_path);
  std::cout << "\n" << llm::FormatFieldCapture(report) << "\n";
  return report.Succeeded() ? ExitCode::kOk : ExitCode::kProvider;
}

}  // namespace pu::tools
