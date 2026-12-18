// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/model_listing.hpp"
#include "pu/llm/route_adapter.hpp"

#include "llm/protocols/messages/provider.hpp"
#include "llm/listing_support.hpp"
#include "pu/products/model_binding.hpp"

#include <algorithm>
#include <sstream>

namespace pu::llm {

namespace {

const products::CatalogShape& OllamaShape() {
  static const products::CatalogShape shape = {
      .path = "/api/tags",
      .container = "models",
      .id_key = "name",
  };
  return shape;
}

const products::CatalogShape& CompatibleCatalogShape() {
  static const products::CatalogShape shape = {
      .path = "/models",
      .container = "data",
      .id_key = "id",
      .efforts_key = "reasoning_effort_levels",
      .context_window = "context_window",
  };
  return shape;
}

}  // namespace

std::optional<products::ListingTarget> OllamaNativeModelLister::Target(const std::string& address) const {
  return products::ListingTarget{address + OllamaShape().path, OllamaShape()};
}

std::optional<products::ListingTarget> OpenAICompatibleModelLister::Target(const std::string& address) const {
  return products::ListingTarget{address + CompatibleCatalogShape().path, CompatibleCatalogShape()};
}

std::optional<products::ListingTarget> MessagesModelLister::Target(const std::string& address) const {
  return products::ListingTarget{address + CompatibleCatalogShape().path, CompatibleCatalogShape()};
}

std::vector<products::ModelEntry> OllamaNativeModelLister::ListModels(const std::string& address,
                                                      const std::string& api_key,
                                                      http::HttpClient& http) const {
  const std::string url = address + OllamaShape().path;
  return ReadFlat(FetchListing(url, api_key, {}, http), OllamaShape(), dialect_, url);
}

std::vector<products::ModelEntry> OpenAICompatibleModelLister::ListModels(const std::string& address,
                                                      const std::string& api_key,
                                                      http::HttpClient& http) const {
  const std::string url = address + CompatibleCatalogShape().path;
  return ReadFlat(FetchListing(url, api_key, {}, http), CompatibleCatalogShape(), dialect_, url);
}

std::vector<products::ModelEntry> MessagesModelLister::ListModels(const std::string& address,
                                                         const std::string& api_key,
                                                         http::HttpClient& http) const {
  const std::string url = address + CompatibleCatalogShape().path;
  std::vector<std::string> headers;
  if (!api_key.empty()) headers.push_back("x-api-key: " + api_key);
  headers.push_back(std::string("anthropic-version: ") + MessagesProvider::kApiVersion);
  return ReadFlat(FetchListing(url, api_key, headers, http, false), CompatibleCatalogShape(), dialect_, url);
}

std::optional<products::ListingTarget> ListingTargetForProduct(const products::ModelBinding& endpoint) {
  const products::RouteSpec& route = endpoint.Route();
  if (route.make_adapter == nullptr) return std::nullopt;
  const std::shared_ptr<RouteAdapter> adapter = route.make_adapter();
  const std::unique_ptr<ModelLister> lister = adapter->MakeListing();
  if (!lister) return std::nullopt;
  return lister->Target(endpoint.address);
}

std::vector<std::string> UnreadCatalogueKeys(const products::ModelBinding& endpoint,
                                             const std::vector<products::ModelEntry>& models) {
  const std::optional<products::ListingTarget> target = ListingTargetForProduct(endpoint);
  if (!target) return {};
  return UnreadKeys(target->shape, models);
}


std::string CapabilityLine(const products::Capabilities& caps) {
  std::ostringstream line;
  auto flag = [&](bool set, const char* name) {
    if (!set) return;
    if (line.tellp() > 0) line << " ";
    line << name;
  };
  flag(caps.supports_tools.value_or(false), "tools");
  flag(caps.supports_images.value_or(false), "images");
  flag(caps.reasoning.has_value(), "reasoning");
  if (caps.reasoning) {
    flag(caps.reasoning->requires_level, "only-reasoning");
    flag(caps.reasoning->can_disable, "reasoning-disable");
    if (caps.reasoning->default_level) {
      if (line.tellp() > 0) line << " ";
      line << "default=" << products::ReasoningEffortName(*caps.reasoning->default_level);
    }
    if (!caps.reasoning->levels.empty()) {
      if (line.tellp() > 0) line << " ";
      std::vector<std::string> levels;
      for (products::ReasoningEffort effort : caps.reasoning->levels) {
        levels.emplace_back(products::ReasoningEffortName(effort));
      }
      line << "levels=" << text::Join(levels);
    }
  }
  if (caps.max_input_tokens.value_or(0) > 0) {
    if (line.tellp() > 0) line << " ";
    line << "max-in=" << *caps.max_input_tokens;
  }
  return line.str();
}

std::string FormatModelList(const std::vector<products::ModelEntry>& models,
                            std::string_view product,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail) {
  const bool active_listed =
      std::any_of(models.begin(), models.end(),
                  [&](const products::ModelEntry& model) { return model.id == active_model; });

  if (models.empty())
    return "No models reported by " + std::string(product) + " at " + std::string(address);

  std::size_t width = 0;
  for (const products::ModelEntry& model : models) width = std::max(width, model.id.size());
  width += std::string(" (active)").size();

  std::ostringstream oss;
  oss << models.size() << " model(s) reported by " << product << " at " << address << ":\n";
  for (const products::ModelEntry& model : models) {
    std::ostringstream left;
    left << model.id;
    if (model.id == active_model) left << " (active)";

    oss << "  " << left.str();
    if (detail == ListingDetail::kCaps) {
      oss << std::string(width > left.str().size() ? width - left.str().size() : 0, ' ') << "  "
          << CapabilityLine(model.caps);
    }
    if (!model.caps.credits.empty()) oss << "  " << model.caps.credits;
    oss << "\n";
  }
  if (!active_model.empty() && !active_listed) {
    oss << "  " << active_model << " (active, not listed by this product)\n";
  }
  return oss.str();
}

}  // namespace pu::llm
