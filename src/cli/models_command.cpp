// SPDX-License-Identifier: GPL-3.0-only

#include "cli/models_command.hpp"

#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "pu/config/agents.hpp"
#include "llm/model_check.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/products/model_listing.hpp"

namespace pu::cli {

namespace {

products::ModelEntry PickEntry(const std::vector<products::ModelEntry>& models,
                            const std::string& entry_id) {
  for (const products::ModelEntry& listed : models) {
    if (listed.id == entry_id) return listed;
  }
  products::ModelEntry entry;
  entry.id = entry_id;
  return entry;
}

}  // namespace

int RunModels(const ModelsOptions& options, const products::ModelBinding& endpoint,
              http::HttpClient& http, std::shared_ptr<http::HttpClient> shared_http,
              const std::string& config_path, const std::string& agent_name) {
  const std::vector<products::ModelEntry> models = llm::ListModels(endpoint, http);

  if (options.shape == ModelShape::kEntry) {
    const std::optional<boost::json::value> entry =
        config::FindRawAgentEntry(config_path, agent_name);
    if (entry) {
      std::cout << config::FormatAgentEntry(PickEntry(models, options.entry_id), *entry) << "\n";
      return 0;
    }
    std::cerr << "cannot read the entry to copy from " << config_path << "\n";
    return 1;
  }

  if (options.shape == ModelShape::kUnread) {
    const std::vector<std::string> unread = products::UnreadCatalogueKeys(endpoint, models);
    if (unread.empty()) {
      std::cout << "every field the catalogue carries is read\n";
    } else {
      std::cout << "fields the catalogue carries that nothing reads:\n";
      for (const std::string& key : unread) std::cout << "  " << key << "\n";
    }
    return 0;
  }

  if (options.shape == ModelShape::kDescribe) {
    const std::optional<products::ModelEntry> entry = products::FindModel(
        products::ProductName(endpoint.product), endpoint.address,
        endpoint.api_key.value_or(""), options.model);
    if (!entry) {
      std::cerr << "model '" << options.model << "' is not in the cached catalogue for "
                << products::ProductName(endpoint.product) << " at " << endpoint.address
                << "\nRun 'pu models --product " << products::ProductName(endpoint.product)
                << "' to refresh the catalogue.\n";
      return 1;
    }
    std::cout << products::FormatModelEntry(*entry) << "\n";
    return 0;
  }

  if (!options.verify) {
    std::cout << products::FormatModelList(
                     models, products::ProductName(endpoint.product), endpoint.address, endpoint.model,
                     options.shape == ModelShape::kCaps ? products::ListingDetail::kCaps
                                                        : products::ListingDetail::kIds)
              << "\n";
    return 0;
  }

  const std::vector<llm::ModelCheck> checks = llm::VerifyModels(endpoint, models, shared_http);
  int answered = 0;
  for (const llm::ModelCheck& check : checks) {
    std::cout << check.model << "  ";
    if (check.answered) {
      std::cout << "ok";
      ++answered;
    } else {
      std::cout << "unavailable: " << check.detail;
    }
    std::cout << "\n";
  }
  std::cout << answered << " of " << checks.size() << " model(s) answered\n";
  return answered == static_cast<int>(checks.size()) ? 0 : 2;
}

}  // namespace pu::cli
