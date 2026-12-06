// SPDX-License-Identifier: GPL-3.0-only
//
// The OpenAI Chat Completions protocol: everything this tree knows about it lives here, so that
// the protocol can be read, changed or removed without visiting the other three.
#include "pu/llm/protocol_spec.hpp"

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

std::string ProbeBody(const model::Endpoint& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"stream_options", {{"include_usage", true}}},
      {"messages", ProbeMessages(prompt)},
  });
}

// The config the OpenAI protocol's provider reads, filled from the endpoint and the route's own
// facts. A schema and a seed are protocol facts here rather than protocol ones: Ollama has no
// `response_format`, so they are filled for the products that do rather than in the filler
// every protocol shares. The headers and the billing come from the route rather than from the
// product's row: what a request says about its caller, and what the call costs, are facts about
// one route and a product's two may not share them.
OpenAIProvider::Config OpenAIConfig(const model::Endpoint& cfg) {
  const model::RouteSpec& route = cfg.Route();
  OpenAIProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  protocol.seed = cfg.seed;
  protocol.billing = route.billing;
  return protocol;
}

std::unique_ptr<pu::LLMProvider> MakeProvider(const model::Endpoint& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http) {
  return std::make_unique<OpenAIProvider>(OpenAIConfig(cfg), std::move(http));
}

}  // namespace

const ProtocolSpec& ChatCompletionsSpec() {
  static const ProtocolSpec shape{
      .protocol = model::Protocol::kChatCompletions,
      .name = "chat-completions",
      .endpoint_path = "/chat/completions",
      .attachments = model::AttachmentFormat::kChatCompletionsBlocks,
      .capabilities = {true, true, true, false, true, true, true, false},
      .reply = kReply,
      .probe_body = &ProbeBody,
      .make_provider = &MakeProvider,
      .make_listing = &MakeListing,
      .listing_headers = &NoListingHeaders,
  };
  return shape;
}

}  // namespace pu::llm
