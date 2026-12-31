// SPDX-License-Identifier: GPL-3.0-only

#include "serve/serve_api_routes.hpp"

#include "pu/config/agents.hpp"
#include "pu/core/json.hpp"
#include "pu/core/tool_result.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/session/message.hpp"
#include "pu/session/session.hpp"
#include "serve/error.hpp"
#include "output_frames.hpp"

#include <system_error>

namespace pu::serve::detail {

boost::json::array SettingsArray(Runtime& runtime);

namespace {

std::string QueryValue(const std::string& query, std::string_view name) {
  std::size_t at = 0;
  while (at < query.size()) {
    const std::size_t end = query.find('&', at);
    const std::string_view pair(query.data() + at,
                                (end == std::string::npos ? query.size() : end) - at);
    const std::size_t eq = pair.find('=');
    if (eq != std::string_view::npos && pair.substr(0, eq) == name) {
      return std::string(pair.substr(eq + 1));
    }
    if (end == std::string::npos) break;
    at = end + 1;
  }
  return {};
}

}  // namespace


boost::json::value HandleApiSession(Call& call, const boost::json::value&) {
  Runtime& runtime = call.runtime;
  auto session = runtime.DefaultSession();
  if (!session) throw std::system_error{errc::no_active_session, "No active session"};

  const products::ModelBinding endpoint = runtime.CurrentModelBinding();
  boost::json::object body;
  body["agent_name"] = session->Spec().agent_name;
  body["product"] = products::ProductName(endpoint.product);
  body["model_binding_model"] = endpoint.model;
  body["model_binding_address"] = endpoint.address;
  if (const auto window = runtime.ContextWindow()) body["context_window"] = *window;
  body["reasoning_effort"] = endpoint.reasoning.effort
                                  ? boost::json::value(std::string(products::ReasoningEffortName(
                                        *endpoint.reasoning.effort)))
                                  : boost::json::value("auto");
  body["reasoning_budget"] = endpoint.reasoning.budget_tokens
                                 ? boost::json::value(*endpoint.reasoning.budget_tokens)
                                 : boost::json::value();
  if (const auto override_effort = runtime.ReasoningEffortOverride()) {
    body["reasoning_effort_override"] =
        std::string(products::ReasoningEffortName(*override_effort));
  }
  if (const auto override_budget = runtime.ReasoningBudgetOverride()) {
    body["reasoning_budget_override"] = *override_budget;
  }
  body["server"] = boost::json::object{
      {"name", WorkspaceLabel(runtime.WorkspaceRoot().string())},
      {"port", call.port},
  };
  body["settings"] = SettingsArray(runtime);

  body["usage_total"] = session::UsageLedger::ToJson(session->Usage().Total());
  boost::json::array tools;
  for (const auto& view : runtime.ToolViews()) {
    tools.emplace_back(boost::json::object{
        {"name", view.name},
        {"description", view.description},
    });
  }
  body["tools"] = std::move(tools);
  return body;
}

boost::json::value HandleApiHistory(Call& call, const boost::json::value&) {
  boost::json::array turns;
  auto session = call.runtime.DefaultSession();
  if (!session) return turns;

  Conversation& conversation = session->Messages();
  const session::UsageLedger& conversation_usage = session->Usage();
  const std::vector<const session::MessageNode*> chain = conversation.Chain();
  for (size_t i = 0; i < chain.size(); ++i) {
    const session::MessageNode& node = *chain[i];
    const ChatMessage msg = session::RenderMessage(node, static_cast<int>(i) + 1);
    boost::json::value item = {
        {"id", msg.id},
        {"role", msg.role},
        {"timestamp", msg.timestamp},
    };
    if (msg.role != "assistant") item.as_object()["content"] = msg.Text();
    for (const ContentBlock& block : msg.content) {
      if (block.IsText()) continue;
      boost::json::array& attached =
          item.as_object().contains("attachments")
              ? item.as_object()["attachments"].as_array()
              : (item.as_object()["attachments"] = boost::json::array()).as_array();
      attached.push_back(boost::json::value{
          {"kind", BlockKindName(block.kind)},
          {"media_type", block.media_type},
          {"name", block.name},
          {"source", block.source},
      });
    }
    if (!msg.tool_call_id.empty()) item.as_object()["tool_call_id"] = msg.tool_call_id;
    if (!msg.tool_name.empty()) item.as_object()["tool_name"] = msg.tool_name;
    if (!msg.output_blocks.empty()) {
      boost::json::array blocks;
      for (const OutputBlock& block : msg.output_blocks) {
        blocks.push_back(outputBlockToUi(block));
      }
      item.as_object()["output_blocks"] = std::move(blocks);
    }

    if (msg.role == kToolRole) {
      const std::string text = msg.Text();
      const ToolResult parsed = ParseToolResult(text);
      item.as_object()["output"] = parsed.valid ? parsed.output : text;
      item.as_object()["error"] = parsed.error;
      if (parsed.valid && !parsed.page.is_null()) item.as_object()["page"] = parsed.page;
    }

    if (const std::optional<session::TurnUsage> usage = conversation_usage.For(node.id)) {
      item.as_object()["usage"] = session::UsageLedger::ToJson(*usage);
    }

    turns.push_back(std::move(item));
  }
  return turns;
}

boost::json::value ModelBindingAsJson(Call& call) {
  const products::ModelBinding current = call.runtime.CurrentModelBinding();
  boost::json::object body{
      {"product", products::ProductName(current.product)},
      {"model", current.model},
      {"address", current.address},
      {"protocol", std::string(products::ProtocolName(current.protocol))},
  };
  if (current.temperature) body["temperature"] = *current.temperature;
  body["max_tokens"] = current.max_tokens ? boost::json::value(*current.max_tokens) : boost::json::value();
  body["top_p"] = current.top_p ? boost::json::value(*current.top_p) : boost::json::value();
  body["frequency_penalty"] = current.frequency_penalty
                                   ? boost::json::value(*current.frequency_penalty)
                                   : boost::json::value();
  body["presence_penalty"] = current.presence_penalty
                                  ? boost::json::value(*current.presence_penalty)
                                  : boost::json::value();
  body["seed"] = current.seed ? boost::json::value(*current.seed) : boost::json::value();
  body["context_window"] =
      current.context_window ? boost::json::value(*current.context_window) : boost::json::value();
  body["reasoning_effort"] = current.reasoning.effort
                                  ? boost::json::value(std::string(products::ReasoningEffortName(
                                        *current.reasoning.effort)))
                                  : boost::json::value("auto");
  body["reasoning_budget"] = current.reasoning.budget_tokens
                                 ? boost::json::value(*current.reasoning.budget_tokens)
                                 : boost::json::value();
  return body;
}

boost::json::value HandleApiModelBinding(Call& call, const boost::json::value&) {
  return ModelBindingAsJson(call);
}

boost::json::value TranscriptionAsJson(Call& call) {
  const config::TranscriptionConfig& voice = call.runtime.CurrentTranscription();
  const config::TranscriptionPatch raw = call.runtime.CurrentTranscriptionPatch();
  const std::string address =
      voice.address.empty() ? call.runtime.CurrentModelBinding().address : voice.address;
  const std::string path = voice.path.empty() && voice.address.empty()
                               ? std::string(products::ProductTranscriptionPath(
                                     call.runtime.CurrentModelBinding().product))
                               : voice.path;
  return boost::json::object{
      {"address", raw.address.empty() ? boost::json::value() : boost::json::value(raw.address)},
      {"path", raw.path.empty() ? boost::json::value() : boost::json::value(raw.path)},
      {"model", raw.model.empty() ? boost::json::value() : boost::json::value(raw.model)},
      {"available", !address.empty() && !path.empty()},
  };
}

boost::json::value WebSearchAsJson(Call& call) {
  const config::WebSearchPatch raw = call.runtime.CurrentWebSearchPatch();
  return boost::json::object{
      {"address", raw.address.empty() ? boost::json::value() : boost::json::value(raw.address)},
      {"path", raw.path.empty() ? boost::json::value() : boost::json::value(raw.path)},
      {"api_key", raw.api_key.empty() ? boost::json::value() : boost::json::value(raw.api_key)},
  };
}

boost::json::value HandleApiWebSearch(Call& call, const boost::json::value&) {
  return WebSearchAsJson(call);
}

boost::json::value HandleApiSetWebSearch(Call& call, const boost::json::value& body) {
  const auto read_string = [&body](const char* key) -> std::string {
    if (!json::HasKey(body, key)) return {};
    const boost::json::value& raw = body.at(key);
    if (!raw.is_string() && !raw.is_null()) {
      throw std::system_error{errc::invalid_body, std::string("'") + key + "' must be a string"};
    }
    std::string text = raw.is_null() ? std::string{} : boost::json::value_to<std::string>(raw);
    const std::string trimmed = text.find_first_not_of(" \t\r\n") == std::string::npos
                                    ? std::string{}
                                    : text;
    return trimmed;
  };
  config::WebSearchPatch patch{
      .address = json::HasKey(body, "address") ? read_string("address")
                                              : call.runtime.CurrentWebSearchPatch().address,
      .path = json::HasKey(body, "path") ? read_string("path")
                                        : call.runtime.CurrentWebSearchPatch().path,
      .api_key = json::HasKey(body, "api_key") ? read_string("api_key")
                                              : call.runtime.CurrentWebSearchPatch().api_key,
  };
  for (const auto& [key, value] : body.as_object()) {
    (void)value;
    if (key == "address" || key == "path" || key == "api_key") continue;
    throw std::system_error{errc::invalid_body, "'" + std::string(key) + "' is not read by this build"};
  }
  if (!patch.address.empty()) {
    if (patch.address.find_first_of(" \t\r\n") != std::string::npos) {
      throw std::system_error{errc::invalid_body, "'address' must not contain spaces"};
    }
    if (patch.address.find("${") == std::string::npos &&
        patch.address.rfind("http://", 0) != 0 && patch.address.rfind("https://", 0) != 0) {
      throw std::system_error{errc::invalid_body, "'address' must start with http:// or https://"};
    }
  }
  if (!patch.path.empty() && patch.path.front() != '/') {
    throw std::system_error{errc::invalid_body, "'path' must start with '/'"};
  }
  call.runtime.SetWebSearch(patch);
  return WebSearchAsJson(call);
}

boost::json::value HandleApiTranscription(Call& call, const boost::json::value&) {
  return TranscriptionAsJson(call);
}

boost::json::value HandleApiSetTranscription(Call& call, const boost::json::value& body) {
  const auto read_string = [&body](const char* key) -> std::string {
    if (!json::HasKey(body, key)) return {};
    const boost::json::value& raw = body.at(key);
    if (!raw.is_string() && !raw.is_null()) {
      throw std::system_error{errc::invalid_body, std::string("'") + key + "' must be a string"};
    }
    std::string text = raw.is_null() ? std::string{} : boost::json::value_to<std::string>(raw);
    const std::string trimmed = text.find_first_not_of(" \t\r\n") == std::string::npos
                                    ? std::string{}
                                    : text;
    return trimmed;
  };
  config::TranscriptionPatch patch{
      .address = json::HasKey(body, "address") ? read_string("address")
                                              : call.runtime.CurrentTranscriptionPatch().address,
      .path = json::HasKey(body, "path") ? read_string("path")
                                        : call.runtime.CurrentTranscriptionPatch().path,
      .model = json::HasKey(body, "model") ? read_string("model")
                                          : call.runtime.CurrentTranscriptionPatch().model,
  };
  for (const auto& [key, value] : body.as_object()) {
    (void)value;
    if (key == "address" || key == "path" || key == "model") continue;
    throw std::system_error{errc::invalid_body, "'" + std::string(key) + "' is not read by this build"};
  }
  if (!patch.address.empty()) {
    if (patch.address.find_first_of(" \t\r\n") != std::string::npos) {
      throw std::system_error{errc::invalid_body, "'address' must not contain spaces"};
    }
    if (patch.address.find("${") == std::string::npos &&
        patch.address.rfind("http://", 0) != 0 && patch.address.rfind("https://", 0) != 0) {
      throw std::system_error{errc::invalid_body, "'address' must start with http:// or https://"};
    }
  }
  if (!patch.path.empty()) {
    if (patch.path.find_first_of(" \t\r\n") != std::string::npos) {
      throw std::system_error{errc::invalid_body, "'path' must not contain spaces"};
    }
    if (patch.path.find("${") == std::string::npos && patch.path.front() != '/') {
      throw std::system_error{errc::invalid_body, "'path' must start with / and contain no spaces"};
    }
  }
  call.runtime.SetTranscription(patch);
  return TranscriptionAsJson(call);
}

boost::json::value HandleApiCapabilities(Call& call, const boost::json::value&) {
  const products::ModelBinding current = call.runtime.CurrentModelBinding();
  const llm::ProtocolCapabilities& capabilities =
      llm::ProtocolSpecFor(current.ProtocolId()).capabilities;
  boost::json::array kinds;
  const std::string name = std::string(products::ProtocolName(current.ProtocolId()));
  if (capabilities.image_input) kinds.emplace_back("image");
  kinds.emplace_back("text");
  if (capabilities.file_input) kinds.emplace_back("file");
  std::string accept;
  for (const boost::json::value& kind : kinds) {
    const std::string k = boost::json::value_to<std::string>(kind);
    if (!accept.empty()) accept += ",";
    if (k == "image") {
      accept += "image/*";
    } else if (k == "file") {
      accept += "application/pdf,application/json,text/*";
    } else {
      accept += "text/*";
    }
  }
  return boost::json::object{
      {"product", products::ProductName(current.product)},
      {"attachments", name},
      {"kinds", std::move(kinds)},
      {"accept", accept},
  };
}

boost::json::value HandleApiProducts(Call&, const boost::json::value&) {
  boost::json::array products;
  boost::json::object routes;
  boost::json::object default_protocols;
  for (const products::Product& product : products::Products()) {
    const std::string name(product.name);
    products.emplace_back(name);
    default_protocols[name] =
        std::string(products::ProtocolName(products::DefaultRoute(product.id).protocol));
    boost::json::array variants;
    for (const products::RouteSpec& variant : product.routes) {
      const auto& caps = llm::ProtocolSpecs()[static_cast<std::size_t>(variant.protocol)].capabilities;
      const bool server_state = llm::SupportsServerState(variant);
      const std::shared_ptr<products::RouteAdapter> adapter =
          products::RouteAdapterFor(product.id, variant.protocol);
      std::vector<std::string> efforts;
      for (products::ReasoningEffort effort : adapter->FallbackEfforts()) {
        efforts.emplace_back(products::ReasoningEffortName(effort));
      }
      variants.emplace_back(boost::json::object{
          {"protocol", products::ProtocolName(variant.protocol)},
          {"address", std::string(variant.default_address)},
          {"efforts", boost::json::value_from(efforts)},
          {"reasoning_control", variant.reasoning_control == products::ReasoningControl::kBudget
                                   ? "budget"
                                   : variant.reasoning_control == products::ReasoningControl::kEffort
                                         ? "effort"
                                         : "none"},
          {"capabilities", boost::json::object{
                               {"streaming", caps.streaming},
                               {"tool_calls", caps.tool_calls},
                               {"image_input", caps.image_input},
                               {"file_input", caps.file_input},
                               {"structured_output", caps.structured_output},
                               {"reasoning", caps.reasoning},
                               {"usage", caps.usage},
                               {"server_state", server_state},
                           }},
      });
    }
    routes[name] = std::move(variants);
  }
  return boost::json::object{{"products", std::move(products)},
                             {"default_protocols", std::move(default_protocols)},
                             {"routes", std::move(routes)}};
}

boost::json::value HandleApiCatalogue(Call& call, const boost::json::value&) {
  const std::string product_name = QueryValue(call.query, "product");
  boost::json::array models;
  std::string error;
  std::string protocol_answered;
  const products::Product* product = products::FindProduct(product_name);
  if (product == nullptr) {
    error = "No product is named '" + product_name + "'.";
  } else {
    const std::string protocol_name = QueryValue(call.query, "protocol");
    if (protocol_name.empty()) {
      throw std::system_error{errc::invalid_body, "Missing 'protocol'; name one of " +
                           std::string(products::ProtocolNamesList())};
    }
    const std::optional<products::Protocol> parsed = products::ParseProtocol(protocol_name);
    if (!parsed) {
      throw std::system_error{errc::invalid_body, "Unknown protocol: " + protocol_name + "; name one of " +
                           std::string(products::ProtocolNamesList())};
    }
    const products::Protocol protocol = *parsed;
    protocol_answered = std::string(products::ProtocolName(protocol));
    const std::string default_address = products::DefaultAddressFor(product->id, protocol);
    products::ModelBinding endpoint;
    endpoint.product = product->id;
    endpoint.protocol = protocol;
    const products::ModelBinding current = call.runtime.CurrentModelBinding();
    const bool same_route = current.product == product->id && current.protocol == protocol;
    endpoint.address = same_route && !current.address.empty() ? current.address : default_address;
    if (endpoint.address.find("${") != std::string::npos) endpoint.address = default_address;
    endpoint.api_key = products::ApiKeyFromEnvironment(product->id);
    try {
      for (const products::ModelEntry& entry : llm::ListModels(endpoint, call.runtime.Http())) {
        boost::json::object item{{"id", entry.id}};
        if (!entry.label.empty()) item["label"] = entry.label;
        if (!entry.summary.empty()) item["summary"] = entry.summary;
        boost::json::array efforts;
        std::optional<std::string> default_effort;
        bool only_reasoning = false;
        bool can_disable = false;
        if (entry.caps.reasoning) {
          for (products::ReasoningEffort effort : entry.caps.reasoning->levels) {
            efforts.emplace_back(products::ReasoningEffortName(effort));
          }
          if (entry.caps.reasoning->default_level) {
            default_effort = std::string(products::ReasoningEffortName(*entry.caps.reasoning->default_level));
          }
          only_reasoning = entry.caps.reasoning->requires_level;
          can_disable = entry.caps.reasoning->can_disable;
        }
        const auto optional_bool = [](const std::optional<bool>& value) {
          return value ? boost::json::value(*value) : boost::json::value();
        };
        item["capabilities"] = boost::json::object{
            {"tools", optional_bool(entry.caps.supports_tools)},
            {"images", optional_bool(entry.caps.supports_images)},
            {"structured_output", optional_bool(entry.caps.supports_structured_output)},
            {"thinking", optional_bool(entry.caps.supports_thinking)},
            {"reasoning", entry.caps.reasoning ? boost::json::value(true) : boost::json::value()},
            {"only_reasoning", only_reasoning},
            {"can_disable_reasoning", can_disable},
            {"efforts", std::move(efforts)},
            {"default_effort", default_effort ? boost::json::value(*default_effort) : boost::json::value()},
            {"modalities", boost::json::object{{"input", boost::json::value_from(entry.caps.modalities_input)}}},
            {"max_input_tokens", entry.caps.max_input_tokens
                                    ? boost::json::value(*entry.caps.max_input_tokens)
                                    : boost::json::value()},
            {"credits", entry.caps.credits.empty() ? boost::json::value()
                                                   : boost::json::value(entry.caps.credits)},
            {"supported_endpoints", boost::json::value_from(entry.caps.supported_endpoints)},
        };
        models.emplace_back(std::move(item));
      }
    } catch (const std::exception& e) {
      error = e.what();
    }
  }
  return boost::json::object{
      {"product", product_name},
      {"protocol", protocol_answered},
      {"models", std::move(models)},
      {"error", std::move(error)},
  };
}

std::string AddressFromBody(const boost::json::value& body, const char* field = "address") {
  if (!json::HasKey(body, field)) return {};
  const boost::json::value& raw = body.at(field);
  if (raw.is_null()) return {};
  if (!raw.is_string()) throw std::system_error{errc::invalid_body, std::string("'") + field + "' must be a string"};
  const std::string address = boost::json::value_to<std::string>(raw);
  if (address.empty()) return {};
  if (address.find("${") != std::string::npos) return address;
  if (address.find_first_of(" \t\r\n") != std::string::npos) {
    throw std::system_error{errc::invalid_body, std::string("'") + field + "' must not contain spaces"};
  }
  if (address.rfind("http://", 0) != 0 && address.rfind("https://", 0) != 0) {
    throw std::system_error{errc::invalid_body, std::string("'") + field + "' must start with http:// or https://"};
  }
  return address;
}

boost::json::value HandleApiSetModelBinding(Call& call, const boost::json::value& body) {
  const std::string product = json::ValueOrDefault<std::string>(body, "product", "");
  const std::string model = json::ValueOrDefault<std::string>(body, "model", "");
  if (product.empty()) throw std::system_error{errc::invalid_body, "Missing 'product'"};
  if (model.empty()) throw std::system_error{errc::invalid_body, "Missing 'model'"};
  const std::optional<products::ProductId> id = products::ParseProductId(product);
  if (!id) {
    throw std::system_error{errc::invalid_body, "Unknown product: " + product + "; name one of " + products::ProductNames()};
  }
  const std::string address = AddressFromBody(body);
  products::ModelBinding next = call.runtime.CurrentModelBinding();
  const std::string protocol_name = json::ValueOrDefault<std::string>(body, "protocol", "");
  if (protocol_name.empty()) {
    throw std::system_error{errc::invalid_body, "Missing 'protocol'; name one of " +
                         std::string(products::ProtocolNamesList())};
  }
  const std::optional<products::Protocol> parsed = products::ParseProtocol(protocol_name);
  if (!parsed) {
    throw std::system_error{errc::invalid_body, "Unknown protocol: " + protocol_name + "; name one of " +
                         std::string(products::ProtocolNamesList())};
  }
  const products::Protocol protocol = *parsed;
  const bool route_changed = next.product != *id || next.protocol != protocol;
  if (route_changed) {
    next.reasoning = products::ReasoningOptions{};
    next.address = address.empty() ? products::DefaultAddressFor(*id, protocol) : address;
  } else if (!address.empty()) {
    next.address = address;
  } else if (json::HasKey(body, "address")) {
    next.address = products::DefaultAddressFor(*id, protocol);
  }
  next.product = *id;
  next.protocol = protocol;
  next.model = model;
  const auto read_number = [&body](std::string_view key, auto clear, std::string_view message,
                                   auto acceptable, auto set, bool clearable = true) {
    const std::string name(key);
    if (!json::HasKey(body, name)) return;
    if (body.at(name).is_null()) {
      if (clearable) clear();
      return;
    }
    if (const std::optional<std::int64_t> want = json::OptionalOrDefault<std::int64_t>(body, name)) {
      if (!acceptable(*want)) throw std::system_error{errc::invalid_body, (std::string("'") + name + "' ") + std::string(message)};
      set(static_cast<int>(*want));
      return;
    }
    throw std::system_error{errc::invalid_body, (std::string("'") + name + "' must be a number")};
  };
  const auto read_float = [&body](std::string_view key, auto clear, std::string_view message,
                                  auto acceptable, auto set) {
    const std::string name(key);
    if (!json::HasKey(body, name)) return;
    if (body.at(name).is_null()) {
      clear();
      return;
    }
    if (const std::optional<double> want = json::OptionalOrDefault<double>(body, name)) {
      if (!acceptable(*want)) throw std::system_error{errc::invalid_body, (std::string("'") + name + "' ") + std::string(message)};
      set(static_cast<float>(*want));
      return;
    }
    throw std::system_error{errc::invalid_body, (std::string("'") + name + "' must be a number")};
  };
  read_float(
      "temperature", [&next] { next.temperature.reset(); }, "must be between 0 and 2",
      [](double v) { return v >= 0.0 && v <= 2.0; },
      [&next](float v) { next.temperature = v; });
  read_number(
      "max_tokens", [&next] { next.max_tokens.reset(); }, "must be positive",
      [](std::int64_t v) { return v > 0; },
      [&next](int v) { next.max_tokens = v; });
  read_float(
      "top_p", [&next] { next.top_p.reset(); }, "must be above 0 and at most 1",
      [](double v) { return v > 0.0 && v <= 1.0; },
      [&next](float v) { next.top_p = v; });
  read_float(
      "frequency_penalty", [&next] { next.frequency_penalty.reset(); }, "must be between -2 and 2",
      [](double v) { return v >= -2.0 && v <= 2.0; },
      [&next](float v) { next.frequency_penalty = v; });
  read_float(
      "presence_penalty", [&next] { next.presence_penalty.reset(); }, "must be between -2 and 2",
      [](double v) { return v >= -2.0 && v <= 2.0; },
      [&next](float v) { next.presence_penalty = v; });
  read_number(
      "seed", [&next] { next.seed.reset(); }, "",
      [](std::int64_t) { return true; },
      [&next](int v) { next.seed = v; });
  read_number(
      "context_window", [&next] { next.context_window.reset(); }, "must be positive",
      [](std::int64_t v) { return v > 0; },
      [&next](int v) { next.context_window = v; }, false);
  if (json::HasKey(body, "reasoning_effort")) {
    if (next.Route().reasoning_control != products::ReasoningControl::kEffort) {
      throw std::system_error{errc::invalid_body, "This route does not carry a reasoning effort"};
    }
    const boost::json::value& raw = body.at("reasoning_effort");
    if (raw.is_null()) {
      next.reasoning.effort.reset();
    } else if (!raw.is_string()) {
      throw std::system_error{errc::invalid_body, "'reasoning_effort' must be a string"};
    } else {
      const std::string name = boost::json::value_to<std::string>(raw);
      if (name == "auto") {
        next.reasoning.effort.reset();
      } else {
        const std::optional<products::ReasoningEffort> effort = products::ParseReasoningEffort(name);
        if (!effort) throw std::system_error{errc::invalid_body, "Unknown reasoning effort '" + name + "'"};
        next.reasoning.effort = effort;
      }
    }
  }
  if (json::HasKey(body, "reasoning_budget")) {
    if (next.Route().reasoning_control != products::ReasoningControl::kBudget) {
      throw std::system_error{errc::invalid_body, "This route does not carry a reasoning budget"};
    }
    const boost::json::value& raw = body.at("reasoning_budget");
    if (raw.is_null()) {
      next.reasoning.budget_tokens.reset();
    } else if (!raw.is_int64() || raw.as_int64() <= 0) {
      throw std::system_error{errc::invalid_body,
                              "'reasoning_budget' must be a positive whole number of tokens"};
    } else {
      next.reasoning.budget_tokens = static_cast<int>(raw.as_int64());
    }
  }
  if (json::HasKey(body, "api_key")) {
    throw std::system_error{errc::invalid_body, "'api_key' is not read: the key is the product's own variable, " +
                          std::string(products::ApiKeyEnvFor(next.product))};
  }
  for (const auto& [key, value] : body.as_object()) {
    if (key == "product" || key == "protocol" || key == "address" || key == "model" ||
        key == "temperature" || key == "max_tokens" || key == "top_p" ||
        key == "frequency_penalty" || key == "presence_penalty" ||
        key == "seed" || key == "stop" || key == "response_schema" ||
        key == "context_window" || key == "reasoning_effort" ||
        key == "reasoning_budget") {
      continue;
    }
    throw std::system_error{errc::invalid_body,
                            "'" + std::string(key) + "' is not read by this build"};
  }
  call.runtime.SwitchModelBinding(next);
  call.runtime.ClearSettings();
  return ModelBindingAsJson(call);
}


boost::json::value HandleApiRewind(Call& call, const boost::json::value& body) {
  const int turn = json::ValueOrDefault<int>(body, "turn", 0);
  if (turn < 1) throw std::system_error{errc::invalid_body, "Missing or invalid 'turn'"};
  if (!call.runtime.RewindBefore(static_cast<size_t>(turn))) throw std::system_error{errc::no_such_turn, "No such turn"};
  return boost::json::object{};
}

boost::json::array SettingsArray(Runtime& runtime) {
  boost::json::array settings;
  for (const session::SettingView& view : runtime.Settings()) {
    settings.push_back(boost::json::object{
        {"name", view.name},
        {"type", view.type},
        {"value", view.value},
        {"source", view.source},
        {"agent_value", view.agent_value},
    });
  }
  return settings;
}

boost::json::value SettingsBody(Runtime& runtime) {
  return boost::json::object{{"settings", SettingsArray(runtime)}};
}

boost::json::value HandleApiSettings(Call& call, const boost::json::value&) {
  return SettingsBody(call.runtime);
}

boost::json::value HandleApiSetSetting(Call& call, const boost::json::value& body) {
  RequireString(body, "name");
  const std::string name = boost::json::value_to<std::string>(body.at("name"));
  const boost::json::value raw =
      json::HasKey(body, "value") ? body.at("value") : boost::json::value();
  call.runtime.SetSetting(name, raw);
  return SettingsBody(call.runtime);
}

boost::json::value HandleApiResetSettings(Call& call, const boost::json::value&) {
  call.runtime.ClearSettings();
  return SettingsBody(call.runtime);
}


}  // namespace pu::serve::detail
