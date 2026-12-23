// SPDX-License-Identifier: GPL-3.0-only
#include "pu/products/model_listing.hpp"

#include "llm/protocols/messages/provider.hpp"
#include "products/listing_support.hpp"
#include "pu/products/model_binding.hpp"

#include <algorithm>
#include <sstream>

namespace pu::products {

namespace {

const CatalogShape& OllamaShape() {
  static const CatalogShape shape = {
      .path = "/api/tags",
      .container = "models",
      .id_key = "name",
  };
  return shape;
}

const CatalogShape& CompatibleCatalogShape() {
  static const CatalogShape shape = {
      .path = "/models",
      .container = "data",
      .id_key = "id",
      .efforts_key = "reasoning_effort_levels",
      .context_window = "context_window",
  };
  return shape;
}

const CatalogShape& NimCatalogShape() {
  static const CatalogShape shape = {
      .path = "/models",
      .container = "data",
      .id_key = "id",
      .model_type = "model_type",
      .supports_tools = "supports_tools",
      .supports_images = "supports_images",
      .supports_structured_output = "supports_structured_output",
      .supports_thinking = "supports_thinking",
      .efforts_key = "reasoning_effort_levels",
      .context_window = "context_window",
      .supported_endpoints = "supported_endpoints",
      .excluded_model_types = {"embedding", "ranking", "ranking-vlm"},
      .excluded_endpoints = {"/v1/decisions", "/v1/systemone"},
  };
  return shape;
}

}  // namespace

std::optional<ListingTarget> OllamaNativeModelLister::Target(const std::string& address) const {
  return ListingTarget{address + OllamaShape().path, OllamaShape()};
}

std::optional<ListingTarget> OpenAICompatibleModelLister::Target(const std::string& address) const {
  return ListingTarget{address + CompatibleCatalogShape().path, CompatibleCatalogShape()};
}

std::optional<ListingTarget> MessagesModelLister::Target(const std::string& address) const {
  return ListingTarget{address + CompatibleCatalogShape().path, CompatibleCatalogShape()};
}

std::optional<ListingTarget> NimModelLister::Target(const std::string& address) const {
  return ListingTarget{address + NimCatalogShape().path, NimCatalogShape()};
}

std::vector<ModelEntry> OllamaNativeModelLister::ListModels(const std::string& address,
                                                      const std::string& api_key,
                                         http::HttpClient& http) const {
  const std::string url = address + OllamaShape().path;
  return ReadFlat(FetchListing(url, api_key, {}, http), OllamaShape(), dialect_, url);
}

std::vector<ModelEntry> OpenAICompatibleModelLister::ListModels(const std::string& address,
                                                      const std::string& api_key,
                                         http::HttpClient& http) const {
  const std::string url = address + CompatibleCatalogShape().path;
  return ReadFlat(FetchListing(url, api_key, {}, http), CompatibleCatalogShape(), dialect_, url);
}

std::vector<ModelEntry> MessagesModelLister::ListModels(const std::string& address,
                                                         const std::string& api_key,
                                    http::HttpClient& http) const {
  const std::string url = address + CompatibleCatalogShape().path;
  std::vector<std::string> headers;
  if (!api_key.empty()) headers.push_back("x-api-key: " + api_key);
  headers.push_back(std::string("anthropic-version: ") + MessagesProvider::kApiVersion);
  return ReadFlat(FetchListing(url, api_key, headers, http, false), CompatibleCatalogShape(), dialect_, url);
}

std::vector<ModelEntry> NimModelLister::ListModels(const std::string& address,
                                                         const std::string& api_key,
                                    http::HttpClient& http) const {
  const std::string url = address + NimCatalogShape().path;
  return ReadFlat(FetchListing(url, api_key, {}, http), NimCatalogShape(), dialect_, url);
}

std::optional<ListingTarget> ListingTargetForProduct(const ModelBinding& endpoint) {
  const RouteSpec& route = endpoint.Route();
  if (route.make_adapter == nullptr) return std::nullopt;
  const std::shared_ptr<RouteAdapter> adapter = route.make_adapter();
  const std::unique_ptr<ModelLister> lister = adapter->MakeListing();
  if (!lister) return std::nullopt;
  return lister->Target(endpoint.address);
}

std::vector<std::string> UnreadCatalogueKeys(const ModelBinding& endpoint,
                                             const std::vector<ModelEntry>& models) {
  const std::optional<ListingTarget> target = ListingTargetForProduct(endpoint);
  if (!target) return {};
  return UnreadKeys(target->shape, models);
}


std::string CapabilityLine(const Capabilities& caps) {
  std::ostringstream line;
  auto flag = [&](bool set, const char* name) {
    if (!set) return;
    if (line.tellp() > 0) line << " ";
    line << name;
  };
  flag(caps.supports_tools.value_or(false), "tools");
  flag(caps.supports_images.value_or(false), "images");
  flag(caps.supports_structured_output.value_or(false), "structured");
  flag(caps.supports_thinking.value_or(false), "thinking");
  flag(caps.reasoning.has_value(), "reasoning");
  if (caps.reasoning) {
    flag(caps.reasoning->requires_level, "only-reasoning");
    flag(caps.reasoning->can_disable, "reasoning-disable");
    if (caps.reasoning->default_level) {
      if (line.tellp() > 0) line << " ";
      line << "default=" << ReasoningEffortName(*caps.reasoning->default_level);
    }
    if (!caps.reasoning->levels.empty()) {
      if (line.tellp() > 0) line << " ";
      std::vector<std::string> levels;
      for (ReasoningEffort effort : caps.reasoning->levels) {
        levels.emplace_back(ReasoningEffortName(effort));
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

std::string FormatModelList(const std::vector<ModelEntry>& models,
                            std::string_view product,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail) {
  const bool active_listed =
      std::any_of(models.begin(), models.end(),
                  [&](const ModelEntry& model) { return model.id == active_model; });

  if (models.empty())
    return "No models reported by " + std::string(product) + " at " + std::string(address);

  std::size_t width = 0;
  for (const ModelEntry& model : models) width = std::max(width, model.id.size());
  width += std::string(" (active)").size();

  std::ostringstream oss;
  oss << models.size() << " model(s) reported by " << product << " at " << address << ":\n";
  for (const ModelEntry& model : models) {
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

}  // namespace pu::products
