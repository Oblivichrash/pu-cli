// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/uuid.hpp"
#include <boost/json.hpp>

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>


#include "pu/llm/llm_provider.hpp"
#include "llm/request_style.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/model/model_binding.hpp"
#include "pu/model/product.hpp"

namespace pu::http {
class HttpClient;
}

namespace pu::llm {

struct ReplyShape {
  std::span<const std::string_view> containers{};
  std::string_view list{};
  std::string_view whole{};
  std::span<const std::string_view> either{};
  std::string_view deepening{};
};

struct ProtocolCapabilities {
  bool streaming = false;
  bool tool_calls = false;
  bool image_input = false;
  bool file_input = false;
  bool structured_output = false;
  bool reasoning = false;
  bool usage = false;
  bool server_state = false;
};

struct ProtocolSpec {
  model::Protocol protocol;
  std::string_view name;
  std::string_view endpoint_path;
  model::AttachmentFormat attachments;
  ProtocolCapabilities capabilities;
  ReplyShape reply;
  std::string (*probe_body)(const model::ModelBinding&, std::string_view prompt);
  std::unique_ptr<LLMProvider> (*make_provider)(const model::ModelBinding&,
                                                std::shared_ptr<http::HttpClient>);
  std::unique_ptr<ModelLister> (*make_listing)();
  std::vector<std::string> (*listing_headers)();
};

const ProtocolSpec& ChatCompletionsSpec();
const ProtocolSpec& OllamaNativeSpec();
const ProtocolSpec& MessagesSpec();
const ProtocolSpec& ResponsesSpec();

std::span<const ProtocolSpec> ProtocolSpecs();

inline const ProtocolSpec& ProtocolSpecFor(model::Protocol protocol) {
  return ProtocolSpecs()[static_cast<std::size_t>(protocol)];
}

// The shape a route speaks: the path it is reached at, the provider it is
// answered by, the probe body it takes and the attachments it carries are the
// protocol's, and a route that copied them could disagree with it.
inline const ProtocolSpec& ShapeOf(const model::RouteSpec& route) {
  return ProtocolSpecs()[static_cast<std::size_t>(route.protocol)];
}

std::string ProbeBodyJson(boost::json::value body);
boost::json::value ProbeMessages(std::string_view prompt);

inline llm::RequestStyle RequestStyleFor(const model::ModelBinding& cfg) {
  const model::RouteSpec& route = cfg.Route();
  llm::RequestStyle style;
  for (const std::string_view line : route.static_headers) style.static_headers.emplace_back(line);
  style.turn_headers = route.per_turn_headers;
  style.conversation_id = uuid::Generate();
  return style;
}

template <typename Config>
void FillProtocolConfig(Config& protocol, const model::ModelBinding& cfg) {
  protocol.protocol = cfg.protocol;
  protocol.address = cfg.address;
  protocol.request_style = RequestStyleFor(cfg);
  protocol.model = cfg.model;
  protocol.temperature = cfg.temperature;
  protocol.api_key = cfg.api_key.value_or("");
  if constexpr (requires { protocol.thinking; }) {
    protocol.thinking = cfg.Thinking();
  }
  if constexpr (requires { protocol.thinking_budget; }) {
    protocol.thinking_budget = cfg.ThinkingBudget();
  }
  protocol.top_p = cfg.top_p;
  protocol.stop = cfg.stop;
}

}  // namespace pu::llm
