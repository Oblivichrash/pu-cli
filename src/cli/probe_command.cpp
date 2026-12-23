// SPDX-License-Identifier: GPL-3.0-only

#include "cli/probe_command.hpp"

#include <filesystem>
#include <iostream>
#include <optional>

#include "pu/core/text.hpp"
#include "pu/llm/field_capture.hpp"
#include "pu/products/listing_probe.hpp"

namespace pu::cli {

int RunProbe(const ProbeOptions& options, const products::ModelBinding& endpoint,
             http::HttpClient& http) {
  if (!options.listing && endpoint.model.empty()) {
    std::cerr << "a probe needs a model: pass --model, or --listing to read the catalogue\n";
    return 1;
  }

  if (options.listing) {
    const products::ListingReport report = products::ProbeListing(endpoint, http);
    std::cout << "\n" << products::FormatListingReport(report) << "\n";
    return report.Succeeded() ? 0 : 2;
  }

  std::optional<std::string> raw_path;
  if (options.save) {
    std::error_code ec;
    std::filesystem::create_directories(options.out_dir, ec);
    if (ec) {
      std::cerr << "cannot create " << options.out_dir << ": " << ec.message() << "\n";
      return 1;
    }
    raw_path = (std::filesystem::path(options.out_dir) /
                (std::string(products::ProductName(endpoint.product)) + ".raw"))
                   .string();
    std::cout << "raw stream: " << *raw_path << "\n";
  }

  const std::string prompt = options.prompt.empty() ? "say hi" : options.prompt;
  const llm::FieldCapture report = llm::CaptureFields(endpoint, http, prompt, raw_path);
  std::cout << "\n" << llm::FormatFieldCapture(report) << "\n";
  return report.Succeeded() ? 0 : 2;
}

}  // namespace pu::cli
