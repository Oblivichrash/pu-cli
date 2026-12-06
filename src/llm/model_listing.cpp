// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/model_listing.hpp"

#include "pu/core/base.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

#include <spdlog/spdlog.h>

#include <map>
#include <set>
#include "pu/llm/anthropic_provider.hpp"
#include "pu/model/endpoint.hpp"

#include <boost/json.hpp>

#include <algorithm>
#include <sstream>

namespace pu::llm {

namespace {

const boost::json::value* Field(const boost::json::object& object, const std::string& name) {
  if (name.empty()) return nullptr;
  const auto it = object.find(name);
  return it == object.end() ? nullptr : &it->value();
}

bool BoolField(const boost::json::object& object, const std::string& name) {
  const boost::json::value* value = Field(object, name);
  return value != nullptr && value->is_bool() && value->as_bool();
}

std::string StringField(const boost::json::object& object, const std::string& name) {
  const boost::json::value* value = Field(object, name);
  return value != nullptr && value->is_string() ? boost::json::value_to<std::string>(*value)
                                                : std::string{};
}

int IntField(const boost::json::object& object, const std::string& name) {
  const boost::json::value* value = Field(object, name);
  return value != nullptr && value->is_int64() ? static_cast<int>(value->as_int64()) : 0;
}

model::Capabilities ReadCapabilities(const boost::json::object& entry, const model::CatalogShape& shape) {
  model::Capabilities caps;
  caps.supports_tools = BoolField(entry, shape.supports_tools);
  caps.supports_images = BoolField(entry, shape.supports_images);
  caps.supports_reasoning = BoolField(entry, shape.supports_reasoning);
  caps.only_reasoning = BoolField(entry, shape.only_reasoning);
  caps.max_input_tokens = IntField(entry, shape.max_input_tokens);
  caps.credits = StringField(entry, shape.credits);

  if (const boost::json::value* parent = Field(entry, shape.effort_parent);
      parent != nullptr && parent->is_object()) {
    caps.default_effort = StringField(parent->as_object(), shape.effort_field);
  }
  return caps;
}

std::vector<std::string> ReadStrings(const boost::json::value& array) {
  if (!array.is_array()) return {};
  std::vector<std::string> values;
  for (const auto& entry : array.as_array()) {
    if (entry.is_string()) values.push_back(boost::json::value_to<std::string>(entry));
  }
  return values;
}

boost::json::value ParseListing(const std::string& url, http::HttpClient& http,
                                const std::vector<std::string>& headers) {
  const std::string body = http.Get(url, headers).body;
  if (body.empty()) return nullptr;
  // A catalogue is read whole and once: nothing here can skip a bad answer and carry on,
  // which is the difference between this call site and a stream frame.
  std::optional<boost::json::value> parsed = json::TryParse(body);
  if (!parsed) {
    throw GenericError("Model listing from " + url + " does not parse as JSON");
  }
  return std::move(*parsed);
}

// So a shape that no longer matches never prints as "the account offers no model".
std::string TopLevelKeys(const boost::json::value& parsed) {
  const boost::json::object* obj = parsed.if_object();
  if (obj == nullptr) return "(not a JSON object)";

  const std::string keys = text::Join(*obj, ", ",
                                      [](const boost::json::key_value_pair& member) {
                                        return std::string(member.key());
                                      });
  return keys.empty() ? "(an empty object)" : keys;
}

const boost::json::array* ArrayAt(const boost::json::value& parsed, const std::string& key) {
  if (!parsed.is_object()) return nullptr;
  const auto it = parsed.as_object().find(key);
  if (it == parsed.as_object().end() || !it->value().is_array()) return nullptr;
  return &it->value().as_array();
}

// An absent key is a vendor this build cannot read and is refused; a key holding null is
// the vendor saying it has nothing, which is an answer.
std::optional<boost::json::array> ContainerOr(const boost::json::value& parsed,
                                             const std::string& key, const char* url) {
  const boost::json::object* obj = parsed.if_object();
  if (obj != nullptr) {
    if (const auto it = obj->find(key); it != obj->end()) {
      if (it->value().is_array()) return it->value().as_array();
      if (it->value().is_null()) return boost::json::array{};
    }
  }
  throw GenericError("Model listing from " + std::string(url) + " carries no \"" + key +
                     "\" array; its top-level keys were: " + TopLevelKeys(parsed));
}

// The menu line and the hover line, read from the object the vendor sent through the names its
// schema declares: the display name, the price coefficient the projection already carries, and
// the input window. A model the catalogue says nothing about keeps an empty label, and the id is
// the whole line.
void FillDisplay(const model::CatalogShape& shape, model::ModelEntry& entry) {
  const boost::json::object* fields = entry.raw.if_object();
  if (fields == nullptr) return;
  const std::string name_key = shape.name_key.empty() ? "name" : shape.name_key;
  const std::vector<std::string> description_keys = shape.description_keys.empty()
      ? std::vector<std::string>{"descriptionZh", "descriptionEn"}
      : shape.description_keys;
  std::vector<std::string> parts;
  if (const auto it = fields->find(name_key);
      it != fields->end() && it->value().is_string()) {
    std::string name = boost::json::value_to<std::string>(it->value());
    if (!name.empty() && name != entry.id) parts.push_back(std::move(name));
  }
  if (!entry.caps.credits.empty()) parts.push_back(entry.caps.credits);
  if (entry.caps.max_input_tokens > 0) {
    parts.push_back(std::to_string(entry.caps.max_input_tokens) + " in");
  }
  if (!parts.empty()) {
    entry.label = entry.id + " — " + parts.front();
    for (std::size_t i = 1; i < parts.size(); ++i) entry.label += " · " + parts[i];
  }
  for (const std::string& key : description_keys) {
    if (const auto it = fields->find(key); it != fields->end() && it->value().is_string()) {
      entry.summary = boost::json::value_to<std::string>(it->value());
      break;
    }
  }
}

std::vector<std::string> UnreadKeys(const model::CatalogShape& shape,
                                    const std::vector<model::ModelEntry>& models) {
  std::map<std::string, int> seen;
  for (const model::ModelEntry& model : models) {
    if (const boost::json::object* fields = model.raw.if_object()) {
      for (const auto& member : *fields) seen[member.key()] += 1;
    }
  }
  std::set<std::string> read = {"id"};
  for (const std::string* key : {&shape.container, &shape.id_key, &shape.nested,
                                 &shape.supports_tools, &shape.supports_images,
                                 &shape.supports_reasoning, &shape.only_reasoning,
                                 &shape.effort_parent, &shape.effort_field,
                                 &shape.max_input_tokens, &shape.context_window,
                                 &shape.credits}) {
    if (!key->empty()) read.insert(*key);
  }
  std::vector<std::string> unread;
  for (const auto& [key, count] : seen) {
    if (!read.contains(key)) unread.push_back(key + " (" + std::to_string(count) + ")");
  }
  return unread;
}

std::string JoinKeys(const std::vector<std::string>& keys) {
  std::string joined;
  for (const std::string& key : keys) {
    if (!joined.empty()) joined += ", ";
    joined += key;
  }
  return joined;
}

std::vector<model::ModelEntry> ReadFlat(const boost::json::value& parsed, const model::CatalogShape& shape,
                                 const std::string& url) {
  const std::optional<boost::json::array> container =
      ContainerOr(parsed, shape.container, url.c_str());

  std::vector<model::ModelEntry> models;
  for (const auto& entry : *container) {
    if (!entry.is_object()) continue;
    const auto& fields = entry.as_object();
    const std::string id = StringField(fields, shape.id_key);
    if (id.empty()) continue;
    model::Capabilities caps = ReadCapabilities(fields, shape);
    // A window is not a capability a vendor promises, so it is read only when no capability
    // field named one: a product that states it says so in its shape, and the rest say nothing.
    if (caps.max_input_tokens == 0) {
      caps.max_input_tokens = IntField(fields, shape.context_window);
    }
    model::ModelEntry model{id, std::move(caps), {}, {}, entry};
    FillDisplay(shape, model);
    models.push_back(std::move(model));
  }
  const std::vector<std::string> unread = UnreadKeys(shape, models);
  if (!unread.empty()) {
    spdlog::debug("catalogue fields nothing reads at {}: {}", url, JoinKeys(unread));
  }
  return models;
}

std::vector<model::ModelEntry> ReadTencentCatalog(const boost::json::value& parsed, const model::CatalogShape& shape,
                                     const std::string& url) {
  const boost::json::object* top = parsed.if_object();
  const boost::json::value* payload = nullptr;
  if (top != nullptr) {
    if (const auto it = top->find("data"); it != top->end() && it->value().is_object()) {
      payload = &it->value();
    }
  }
  if (payload == nullptr) {
    throw GenericError("Model listing from " + url + " carries no \"data\" object; its top-level "
                       "keys were: " + TopLevelKeys(parsed));
  }

  // Two lists answer two different questions, and the page asks both. `data.models` is every
  // model the account is offered, each with the capabilities and the window a reader weighs one
  // by; `data.agents[].models` is the subset one agent may run, which is what a turn can name.
  // Reading only the second answered "what can this agent start" to a reader who asked "what can
  // I pick", and the menu came up short by every model the agent did not happen to list -- or
  // empty, when the account's config states its agents as null.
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
      model::ModelEntry model{id, ReadCapabilities(fields, shape), {}, {}, item};
      FillDisplay(shape, model);
      models.push_back(std::move(model));
    }
  }

  // The agent's names come second, and only where the wider catalogue did not already carry
  // them: a name only an agent lists is still one a turn can name, but it answers with nothing
  // about itself, so it arrives as an id with no capabilities rather than displacing the entry
  // that does.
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
    spdlog::debug("catalogue fields nothing reads at {}: {}", url, JoinKeys(unread));
  }
  return models;
}

boost::json::value FetchListing(std::string_view url, const std::string& api_key,
                                const std::vector<std::string>& headers,
                                http::HttpClient& http, bool bearer = true) {
  std::vector<std::string> all = headers;
  // A catalogue read authenticates the way its product's chat endpoint does. Anthropic reads
  // `x-api-key` and refuses a bearer, so the key header is the caller's to choose rather than
  // this function's to assume.
  if (!api_key.empty() && bearer) all.push_back(http::BearerHeader(api_key));
  return ParseListing(std::string(url), http, all);
}

}  // namespace

namespace {

const model::CatalogShape& OllamaShape() {
  static const model::CatalogShape shape = {
      .path = "/api/tags",
      .container = "models",
      .id_key = "name",
  };
  return shape;
}

const model::CatalogShape& OpenAIShape() {
  static const model::CatalogShape shape = {
      .path = "/models",
      .container = "data",
      .id_key = "id",
      .context_window = "context_window",
  };
  return shape;
}

const model::CatalogShape& TencentCatalogShape() {
  static const model::CatalogShape shape = {
      .container = "agents",
      .id_key = "models",
      .nested = "models",
      .supports_tools = "supportsToolCall",
      .supports_images = "supportsImages",
      .supports_reasoning = "supportsReasoning",
      .only_reasoning = "onlyReasoning",
      .effort_parent = "reasoning",
      .effort_field = "effort",
      .max_input_tokens = "maxInputTokens",
      .credits = "credits",
  };
  return shape;
}

}  // namespace

std::optional<model::ListingTarget> OllamaModelLister::Target(const std::string& address) const {
  return model::ListingTarget{address + OllamaShape().path, OllamaShape()};
}

std::optional<model::ListingTarget> OpenAIModelLister::Target(const std::string& address) const {
  return model::ListingTarget{address + OpenAIShape().path, OpenAIShape()};
}

std::optional<model::ListingTarget> TencentModelLister::Target(const std::string& address) const {
  return model::ListingTarget{TencentCatalogUrl(address), TencentCatalogShape()};
}

std::optional<model::ListingTarget> AnthropicModelLister::Target(const std::string& address) const {
  return model::ListingTarget{address + OpenAIShape().path, OpenAIShape()};
}

std::optional<model::ListingTarget> ListingTargetForVendor(const model::Endpoint& endpoint) {
  // The lister the vendor table names decides both where the catalogue lives and how it
  // reads: a probe cannot disagree with a listing about either, because there is one answer.
  const std::unique_ptr<pu::ModelLister> lister = endpoint.Route().make_listing();
  if (!lister) return std::nullopt;
  return lister->Target(endpoint.address);
}

std::vector<model::ModelEntry> OllamaModelLister::ListModels(const std::string& address,
                                                      const std::string& api_key,
                                                      http::HttpClient& http) const {
  const std::string url = address + OllamaShape().path;
  return ReadFlat(FetchListing(url, api_key, {}, http), OllamaShape(), url);
}

std::vector<model::ModelEntry> OpenAIModelLister::ListModels(const std::string& address,
                                                      const std::string& api_key,
                                                      http::HttpClient& http) const {
  const std::string url = address + OpenAIShape().path;
  return ReadFlat(FetchListing(url, api_key, {}, http), OpenAIShape(), url);
}

std::vector<model::ModelEntry> AnthropicModelLister::ListModels(const std::string& address,
                                                         const std::string& api_key,
                                                         http::HttpClient& http) const {
  // `GET /v1/models` answers the same `{"data":[{"id":...}]}` shape the OpenAI catalogue does,
  // so the same reader is used; what differs is the headers the request must carry and that a
  // key sent as a bearer is not the header this API reads.
  const std::string url = address + OpenAIShape().path;
  std::vector<std::string> headers;
  if (!api_key.empty()) headers.push_back("x-api-key: " + api_key);
  headers.push_back(std::string("anthropic-version: ") + AnthropicProvider::kApiVersion);
  return ReadFlat(FetchListing(url, api_key, headers, http, false), OpenAIShape(), url);
}

TencentModelLister::TencentModelLister(std::vector<std::string> headers)
    : headers_(std::move(headers)) {}

std::vector<model::ModelEntry> TencentModelLister::ListModels(const std::string& address,
                                                         const std::string& api_key,
                                                         http::HttpClient& http) const {
  const std::string url = TencentCatalogUrl(address);
  return ReadTencentCatalog(FetchListing(url, api_key, headers_, http), TencentCatalogShape(), url);
}

std::vector<std::string> UnreadCatalogueKeys(const model::Endpoint& endpoint,
                                             const std::vector<model::ModelEntry>& models) {
  const std::optional<model::ListingTarget> target = ListingTargetForVendor(endpoint);
  if (!target) return {};
  return UnreadKeys(target->shape, models);
}

std::vector<model::ModelEntry> ReadCatalogue(const std::string& url, const std::string& api_key,
                                             const std::vector<std::string>& headers,
                                             http::HttpClient& http, const model::CatalogShape& shape) {
  return ReadFlat(FetchListing(url, api_key, headers, http), shape, url);
}

std::string CapabilityLine(const model::Capabilities& caps) {
  // The columns that decide between two models a reader has already narrowed to. Each says what
  // it knows and nothing where it was told nothing: a blank column is "this vendor did not
  // say" rather than "no".
  std::ostringstream line;
  auto flag = [&](bool set, const char* name) {
    if (!set) return;
    if (line.tellp() > 0) line << " ";
    line << name;
  };
  flag(caps.supports_tools, "tools");
  flag(caps.supports_images, "images");
  flag(caps.supports_reasoning, "reasoning");
  // The one flag that predicts a request the vendor refuses: an effort is mandatory here,
  // and a turn that sends none is answered 400.
  flag(caps.only_reasoning, "only-reasoning");
  if (!caps.default_effort.empty()) {
    if (line.tellp() > 0) line << " ";
    line << "effort=" << caps.default_effort;
  }
  if (caps.max_input_tokens > 0) {
    if (line.tellp() > 0) line << " ";
    line << "max-in=" << caps.max_input_tokens;
  }
  return line.str();
}

std::string FormatModelList(const std::vector<model::ModelEntry>& models,
                            std::string_view vendor,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail) {
  // A listing is the subset its agent may run, which the endpoint's own model can sit outside;
  // the running model is named rather than dropped from the one row that matters.
  const bool active_listed =
      std::any_of(models.begin(), models.end(),
                  [&](const model::ModelEntry& model) { return model.id == active_model; });

  if (models.empty())
    return "No models reported by " + std::string(vendor) + " at " + std::string(address);

  // The id column is as wide as the longest id, so the columns beside it line up: a table
  // whose columns move per row is one a reader has to parse twice.
  std::size_t width = 0;
  for (const model::ModelEntry& model : models) width = std::max(width, model.id.size());
  width += std::string(" (active)").size();

  std::ostringstream oss;
  oss << models.size() << " model(s) reported by " << vendor << " at " << address << ":\n";
  for (const model::ModelEntry& model : models) {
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
    oss << "  " << active_model << " (active, not listed by this vendor)\n";
  }
  return oss.str();
}

}  // namespace pu::llm
