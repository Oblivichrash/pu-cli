// SPDX-License-Identifier: GPL-3.0-only

#include "pu/tools/models_command.hpp"

#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "pu/config/agents.hpp"
#include "pu/llm/model_check.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/model_listing.hpp"

namespace pu::tools {

namespace {

model::ModelEntry PickEntry(const std::vector<model::ModelEntry>& models,
                            const std::string& entry_id) {
  for (const model::ModelEntry& listed : models) {
    if (listed.id == entry_id) return listed;
  }
  model::ModelEntry entry;
  entry.id = entry_id;
  return entry;
}

}  // namespace

ExitCode RunModels(const ModelsOptions& options, const model::Endpoint& endpoint,
                   http::HttpClient& http, std::shared_ptr<http::HttpClient> shared_http,
                   const std::string& config_path, const std::string& agent_name) {
  const std::vector<model::ModelEntry> models = llm::ListModels(endpoint, http);

  if (options.shape == ModelShape::kEntry) {
    const std::optional<boost::json::value> entry =
        config::FindRawAgentEntry(config_path, agent_name);
    if (entry) {
      std::cout << config::FormatAgentEntry(PickEntry(models, options.entry_id), *entry) << "\n";
      return ExitCode::kOk;
    }
    std::cerr << "cannot read the entry to copy from " << config_path << "\n";
    return ExitCode::kUsage;
  }

  if (options.shape == ModelShape::kUnread) {
    const std::vector<std::string> unread = llm::UnreadCatalogueKeys(endpoint, models);
    if (unread.empty()) {
      std::cout << "every field the catalogue carries is read\n";
    } else {
      std::cout << "fields the catalogue carries that nothing reads:\n";
      for (const std::string& key : unread) std::cout << "  " << key << "\n";
    }
    return ExitCode::kOk;
  }

  if (!options.verify) {
    std::cout << llm::FormatModelList(
                     models, model::VendorName(endpoint.vendor), endpoint.address, endpoint.model,
                     options.shape == ModelShape::kCaps ? llm::ListingDetail::kCaps
                                                        : llm::ListingDetail::kIds)
              << "\n";
    return ExitCode::kOk;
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
  return answered == static_cast<int>(checks.size()) ? ExitCode::kOk : ExitCode::kProvider;
}

}  // namespace pu::tools
