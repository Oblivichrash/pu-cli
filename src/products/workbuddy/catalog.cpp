// SPDX-License-Identifier: GPL-3.0-only
#include "products/workbuddy/catalog.hpp"

#include "products/listing_support.hpp"
#include "products/catalogue.hpp"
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
    throw std::system_error{core::provider_errc::bad_response,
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

std::unique_ptr<products::ModelLister> MakeWorkBuddyLister(
    std::vector<std::string> headers) {
  return std::make_unique<ShapeModelLister>(ShapeModelLister::Options{
      .shape = WorkBuddyCatalogShape(),
      .dialect = WorkBuddyEffortDialect(),
      .url = [](const std::string& address) { return WorkBuddyCatalogUrl(address); },
      .headers = [headers = std::move(headers)](const std::string&) { return headers; },
      .auth = core::BearerAuth(),
      .parser = [](const boost::json::value& parsed, const std::string& url,
                   const CatalogShape&, const ReasoningDialect&) {
        return ReadWorkBuddyCatalog(parsed, url);
      },
  });
}

}  // namespace pu::products
