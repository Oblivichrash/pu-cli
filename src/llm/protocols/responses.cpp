// SPDX-License-Identifier: GPL-3.0-only
//
// The OpenAI Responses protocol: a turn is a list of *items* rather than of messages, the system
// prompt is `instructions`, and the reply is a stream of events whose `type` names each one.
#include "pu/llm/protocol_spec.hpp"

#include "pu/llm/responses_provider.hpp"
#include "pu/llm/model_listing.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::llm {
namespace {

constexpr std::string_view kContainers[] = {"item", "response", "usage"};

// The event's kind is at the top level and the interesting half nests under `item` or
// `response`; an item that carries the answer states its own `usage` inside it.
constexpr ReplyShape kReply{.containers = kContainers, .deepening = "item"};

std::unique_ptr<pu::LLMProvider> MakeProvider(const model::Endpoint& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http) {
  ResponsesProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  // From the route rather than the product's row: a product's two protocols may be billed
  // differently, and this one may report nothing where its sibling reports credits.
  protocol.billing = cfg.Route().billing;
  return std::make_unique<ResponsesProvider>(std::move(protocol), std::move(http));
}

// The catalogue is the product's and not the protocol's, so the OpenAI lister reads it here too.
std::unique_ptr<pu::ModelLister> MakeListing() { return std::make_unique<OpenAIModelLister>(); }

std::vector<std::string> NoListingHeaders() { return {}; }

std::string ProbeBody(const model::Endpoint& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"input",
       boost::json::array{boost::json::value{
           {"type", "message"},
           {"role", "user"},
           {"content",
            boost::json::array{boost::json::value{{"type", "input_text"},
                                                  {"text", std::string(prompt)}}}},
       }}},
  });
}

}  // namespace

const ProtocolSpec& ResponsesSpec() {
  static const ProtocolSpec shape{
      .protocol = model::Protocol::kResponses,
      .name = "responses",
      .endpoint_path = "/responses",
      .attachments = model::AttachmentFormat::kChatCompletionsBlocks,
      .capabilities = {true, true, true, false, true, true, true, true},
      .reply = kReply,
      .probe_body = &ProbeBody,
      .make_provider = &MakeProvider,
      .make_listing = &MakeListing,
      .listing_headers = &NoListingHeaders,
  };
  return shape;
}

}  // namespace pu::llm
