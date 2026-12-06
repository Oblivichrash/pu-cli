// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pu/core/base.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/request_style.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/model/vendor.hpp"

namespace pu::http {
class HttpClient;
}

namespace pu::llm {

// Which members of a reply frame hold something worth filing, and under which name.
//
// Every protocol states the same thing differently, but says it the same way each time: the keys
// at the top level are part of the answer, and the interesting half of an event is an object
// under a member whose name says which event it came from. So a protocol is the list of those
// members, plus the places where they do not arrive in one step.
struct ReplyShape {
  std::span<const std::string_view> containers{};
  std::string_view list{};
  std::string_view whole{};
  std::span<const std::string_view> either{};
  std::string_view deepening{};
};

// What a protocol can carry. This is a protocol-level statement, not a promise that every route
// carrying it can; a product's route may narrow these facts where its endpoint does not answer
// them all.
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

// Everything one protocol brings: how its reply is read, what a one-turn probe posts to it, how a
// turn is built against it, and how its catalogue is read. One file per protocol, exporting one of
// these, so adding a protocol is adding a file and a row rather than editing four files that each
// hold every protocol side by side.
struct ProtocolSpec {
  model::Protocol protocol;
  std::string_view name;
  std::string_view endpoint_path;
  model::AttachmentFormat attachments;
  ProtocolCapabilities capabilities;
  ReplyShape reply;
  std::string (*probe_body)(const model::Endpoint&, std::string_view prompt);
  std::unique_ptr<LLMProvider> (*make_provider)(const model::Endpoint&,
                                                std::shared_ptr<http::HttpClient>);
  std::unique_ptr<ModelLister> (*make_listing)();
  std::vector<std::string> (*listing_headers)();
};

const ProtocolSpec& ChatCompletionsSpec();
const ProtocolSpec& OllamaNativeSpec();
const ProtocolSpec& MessagesSpec();
const ProtocolSpec& ResponsesSpec();

std::span<const ProtocolSpec> ProtocolSpecs();

// The pieces more than one protocol builds with. A probe asks the smallest question a product
// answers, and three of the four protocols spell that question the same way; a turn is filled from
// the endpoint the same way on every protocol that carries the field.
std::string ProbeBodyJson(boost::json::value body);
boost::json::value ProbeMessages(std::string_view prompt);

// Copies the fields every provider's config carries. Anthropic's has no `seed`, so it is left
// to each caller rather than filled here.
inline llm::RequestStyle RequestStyleFor(const model::Endpoint& cfg) {
  const model::RouteSpec& route = cfg.Route();
  llm::RequestStyle style;
  for (const std::string_view line : route.static_headers) style.static_headers.emplace_back(line);
  style.turn_headers = route.per_turn_headers;
  style.conversation_id = uuid::Generate();
  return style;
}

template <typename Config>
void FillProtocolConfig(Config& protocol, const model::Endpoint& cfg) {
  protocol.address = cfg.address;
  protocol.endpoint_path = cfg.Route().endpoint_path;
  protocol.request_style = RequestStyleFor(cfg);
  protocol.model = cfg.model;
  protocol.temperature = cfg.temperature;
  protocol.api_key = cfg.api_key.value_or("");
  protocol.thinking = cfg.thinking;
  protocol.top_p = cfg.top_p;
  protocol.stop = cfg.stop;
}

}  // namespace pu::llm
