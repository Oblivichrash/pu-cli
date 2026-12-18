// SPDX-License-Identifier: GPL-3.0-only
#include "products/workbuddy/catalog.hpp"

#include "llm/listing_support.hpp"

#include <boost/json.hpp>

#include <string>
#include <system_error>
#include <vector>

namespace pu::products {
namespace {

using llm::ArrayAt;
using llm::BoolField;
using llm::Field;
using llm::FillDisplay;
using llm::ReadStrings;
using llm::StringField;
using llm::TopLevelKeys;
using llm::UnreadKeys;

const model::CatalogShape& WorkBuddyCatalogShape() {
  static const model::CatalogShape shape = {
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

void ApplyWorkBuddyReasoning(const boost::json::object& fields, model::Capabilities& caps) {
  const boost::json::value* reasoning = Field(fields, "reasoning");
  if (reasoning == nullptr || !reasoning->is_object()) return;
  const boost::json::object& object = reasoning->as_object();
  if (const boost::json::value* disable = Field(object, "canDisableThinking");
      disable != nullptr && disable->is_bool()) {
    caps.can_disable_thinking = disable->as_bool();
  }
  caps.default_effort = StringField(object, "defaultEffort");
  if (caps.default_effort.empty()) caps.default_effort = StringField(object, "effort");
  if (const boost::json::value* efforts = Field(object, "supportedEfforts");
      efforts != nullptr && efforts->is_array()) {
    caps.efforts = ReadStrings(*efforts);
  }
  for (const std::string& level : caps.efforts) {
    if (level.empty() || level == "off" || level == "none") continue;
    caps.supported_reasoning_levels.push_back(level);
  }
  if (caps.supports_images) caps.modalities_input = {"text", "image"};
}

std::vector<model::ModelEntry> ReadWorkBuddyCatalog(const boost::json::value& parsed,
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

  const model::CatalogShape& shape = WorkBuddyCatalogShape();
  std::vector<model::ModelEntry> models;
  std::vector<std::string> listed;
  if (const boost::json::array* catalogue = ArrayAt(*payload, shape.id_key);
      catalogue != nullptr) {
    for (const auto& item : *catalogue) {
      if (!item.is_object()) continue;
      const auto& fields = item.as_object();
      const std::string id = StringField(fields, "id");
      if (id.empty()) continue;
      listed.push_back(id);
      model::Capabilities caps = llm::ReadCapabilities(fields, shape);
      ApplyWorkBuddyReasoning(fields, caps);
      model::ModelEntry model{id, std::move(caps), {}, {}, item};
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
          model::ModelEntry entry;
          entry.id = id;
          models.push_back(std::move(entry));
        }
      }
    }
  }
  const std::vector<std::string> unread = UnreadKeys(shape, models);
  if (!unread.empty()) {
    spdlog::debug("catalogue fields nothing reads at {}: {}", url, llm::JoinKeys(unread));
  }
  return models;
}

}  // namespace

WorkBuddyModelLister::WorkBuddyModelLister(std::vector<std::string> headers)
    : headers_(std::move(headers)) {}

std::optional<model::ListingTarget> WorkBuddyModelLister::Target(const std::string& address) const {
  return model::ListingTarget{WorkBuddyCatalogUrl(address), WorkBuddyCatalogShape()};
}

std::vector<model::ModelEntry> WorkBuddyModelLister::ListModels(const std::string& address,
                                                              const std::string& api_key,
                                                              http::HttpClient& http) const {
  const std::string url = WorkBuddyCatalogUrl(address);
  return ReadWorkBuddyCatalog(llm::FetchListing(url, api_key, headers_, http), url);
}

}  // namespace pu::products
