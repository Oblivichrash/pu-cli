// SPDX-License-Identifier: GPL-3.0-only
#include "products/workbuddy/catalog.hpp"

#include "products/listing_support.hpp"
#include "products/support.hpp"

#include <boost/json.hpp>

#include <string>
#include <system_error>
#include <vector>

namespace pu::products {
namespace {

using products::ArrayAt;
using products::Field;
using products::FillDisplay;
using products::ReadStrings;
using products::StringField;
using products::TopLevelKeys;
using products::UnreadKeys;

const products::CatalogShape& WorkBuddyCatalogShape() {
  static const products::CatalogShape shape = {
      .container = "agents",
      .id_key = "models",
      .nested = "models",
      .supports_tools = "supportsToolCall",
      .supports_images = "supportsImages",
      .supports_reasoning = "supportsReasoning",
      .only_reasoning = "onlyReasoning",
      .max_input_tokens = "maxInputTokens",
      .credits = "credits",
  };
  return shape;
}

void ApplyWorkBuddyReasoning(const boost::json::object& fields, products::Capabilities& caps) {
  const products::ReasoningDialect dialect = WorkBuddyEffortDialect();
  const boost::json::value* reasoning = Field(fields, "reasoning");
  if (reasoning == nullptr || !reasoning->is_object()) return;
  const boost::json::object& object = reasoning->as_object();
  products::ReasoningSupport support;
  if (caps.reasoning) support.requires_level = caps.reasoning->requires_level;
  if (const boost::json::value* disable = Field(object, "canDisableThinking");
      disable != nullptr && disable->is_bool()) {
    support.can_disable = disable->as_bool();
  }
  std::string native_default = StringField(object, "defaultEffort");
  if (native_default.empty()) native_default = StringField(object, "effort");
  if (const std::optional<products::ReasoningEffort> effort =
          products::CanonicalEffort(dialect, native_default);
      effort) {
    support.default_level = effort;
  }
  if (const boost::json::value* efforts = Field(object, "supportedEfforts");
      efforts != nullptr && efforts->is_array()) {
    for (const std::string& native : ReadStrings(*efforts)) {
      const std::optional<products::ReasoningEffort> effort =
          products::CanonicalEffort(dialect, native);
      if (effort) support.levels.push_back(*effort);
    }
  }
  caps.reasoning = std::move(support);
  if (caps.supports_images.value_or(false)) caps.modalities_input = {"text", "image"};
}

std::vector<products::ModelEntry> ReadWorkBuddyCatalog(const boost::json::value& parsed,
                                                  const std::string& url) {
  const boost::json::object* top = parsed.if_object();
  const boost::json::value* payload = nullptr;
  if (top != nullptr) {
    if (const auto it = top->find("data"); it != top->end() && it->value().is_object()) {
      payload = &it->value();
    }
  }
  if (payload == nullptr) {
    throw std::system_error{llm::errc::bad_response,
                            "Model listing from " + url +
                                " carries no \"data\" object; its top-level keys were: " +
                                TopLevelKeys(parsed)};
  }

  const products::CatalogShape& shape = WorkBuddyCatalogShape();
  std::vector<products::ModelEntry> models;
  std::vector<std::string> listed;
  if (const boost::json::array* catalogue = ArrayAt(*payload, shape.id_key);
      catalogue != nullptr) {
    for (const auto& item : *catalogue) {
      if (!item.is_object()) continue;
      const auto& fields = item.as_object();
      const std::string id = StringField(fields, "id");
      if (id.empty()) continue;
      listed.push_back(id);
      products::Capabilities caps = products::ReadCapabilities(fields, shape, WorkBuddyEffortDialect());
      ApplyWorkBuddyReasoning(fields, caps);
      products::ModelEntry model{id, std::move(caps), {}, {}, item};
      FillDisplay(shape, model);
      models.push_back(std::move(model));
    }
  }

  if (const boost::json::array* agents = ArrayAt(*payload, shape.container); agents != nullptr) {
    for (const auto& agent : *agents) {
      if (!agent.is_object()) continue;
      if (const boost::json::value* list = Field(agent.as_object(), shape.nested);
          list != nullptr) {
        for (const std::string& id : ReadStrings(*list)) {
          if (std::find(listed.begin(), listed.end(), id) != listed.end()) continue;
          listed.push_back(id);
          products::ModelEntry entry;
          entry.id = id;
          models.push_back(std::move(entry));
        }
      }
    }
  }
  const std::vector<std::string> unread = UnreadKeys(shape, models);
  if (!unread.empty()) {
    spdlog::debug("catalogue fields nothing reads at {}: {}", url, products::JoinKeys(unread));
  }
  return models;
}

}  // namespace

WorkBuddyModelLister::WorkBuddyModelLister(std::vector<std::string> headers)
    : headers_(std::move(headers)) {}

std::optional<products::ListingTarget> WorkBuddyModelLister::Target(const std::string& address) const {
  return products::ListingTarget{WorkBuddyCatalogUrl(address), WorkBuddyCatalogShape()};
}

std::vector<products::ModelEntry> WorkBuddyModelLister::ListModels(const std::string& address,
                                                              const std::string& api_key,
                                                              http::HttpClient& http) const {
  const std::string url = WorkBuddyCatalogUrl(address);
  return ReadWorkBuddyCatalog(products::FetchListing(url, api_key, headers_, http), url);
}

}  // namespace pu::products
