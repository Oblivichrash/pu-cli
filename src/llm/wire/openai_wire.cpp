// SPDX-License-Identifier: GPL-3.0-only
//
// The OpenAI Chat Completions wire: everything this tree knows about it lives here, so that
// the wire can be read, changed or removed without visiting the other three.
#include "pu/llm/wire_shape.hpp"

#include "pu/core/base.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/llm/openai_provider.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::llm {
namespace {

constexpr std::string_view kContainers[] = {"usage"};
constexpr std::string_view kEither[] = {"delta", "message"};

constexpr ReplyShape kReply{
    .containers = kContainers,
    .list = "choices",
    .whole = "choice",
    .either = kEither,
    .deepening = "usage",
};

std::unique_ptr<pu::ModelLister> MakeListing() { return std::make_unique<OpenAIModelLister>(); }

std::vector<std::string> NoListingHeaders() { return {}; }

std::string ProbeBody(const model::Backend& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"stream_options", {{"include_usage", true}}},
      {"messages", ProbeMessages(prompt)},
  });
}

// The config the OpenAI wire's provider reads, filled from the backend and the route's own
// facts. A schema and a seed are wire facts here rather than protocol ones: Ollama has no
// `response_format`, so they are filled for the products that do rather than in the filler
// every wire shares. The headers and the billing come from the route rather than from the
// product's row: what a request says about its caller, and what the call costs, are facts about
// one route and a product's two may not share them.
OpenAIProvider::Config OpenAIConfig(const model::Backend& cfg) {
  const model::WireVariant& route = cfg.Route();
  OpenAIProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  protocol.seed = cfg.seed;
  protocol.billing = route.billing;
  if (!route.static_headers.empty() || route.per_turn_headers != nullptr) {
    const std::string conversation_id = uuid::Generate();
    protocol.extra_headers = [route, conversation_id] {
      std::vector<std::string> headers;
      for (const std::string_view line : route.static_headers)
        headers.emplace_back(line);
      if (route.per_turn_headers != nullptr) {
        const std::vector<std::string> turn = route.per_turn_headers(conversation_id);
        headers.insert(headers.end(), turn.begin(), turn.end());
      }
      return headers;
    };
  }
  return protocol;
}

std::unique_ptr<pu::LLMProvider> MakeProvider(const model::Backend& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http) {
  return std::make_unique<OpenAIProvider>(OpenAIConfig(cfg), std::move(http));
}

}  // namespace

const WireShape& OpenAIWire() {
  static const WireShape shape{
      .protocol = model::WireProtocol::kChatCompletions,
      .reply = kReply,
      .probe_body = &ProbeBody,
      .make_provider = &MakeProvider,
      .make_listing = &MakeListing,
      .listing_headers = &NoListingHeaders,
  };
  return shape;
}

}  // namespace pu::llm
