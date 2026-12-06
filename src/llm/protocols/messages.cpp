// SPDX-License-Identifier: GPL-3.0-only
//
// The Anthropic Messages protocol: content is a block list, the reply is dispatched on the SSE
// `event:` name, `max_tokens` is required, and every route wants a version header.
#include "pu/llm/protocol_spec.hpp"

#include "pu/llm/anthropic_provider.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::llm {
namespace {

constexpr std::string_view kContainers[] = {"message", "delta", "content_block", "usage", "error"};

constexpr ReplyShape kReply{.containers = kContainers};

std::unique_ptr<pu::LLMProvider> MakeProvider(const model::Endpoint& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http) {
  AnthropicProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  // This API states a cap that thinking must fit inside; the endpoint's is optional and this
  // route's is required, so an absent one takes the default the provider states rather than
  // sending nothing to a route that refuses it.
  protocol.max_tokens = cfg.max_tokens.value_or(protocol.max_tokens);
  return std::make_unique<AnthropicProvider>(std::move(protocol), std::move(http));
}

std::unique_ptr<pu::ModelLister> MakeListing() { return std::make_unique<AnthropicModelLister>(); }

// The key is not closed over here: `listing_headers` takes no argument, and the key is handed
// to the listing fetch separately, where the lister puts it under `x-api-key`.
std::vector<std::string> ListingHeaders() {
  return {std::string("anthropic-version: ") + AnthropicProvider::kApiVersion};
}

// The cap is a required field here, so a probe that left it out would be answered 400 and
// report a refusal about a request shape the provider never sends.
std::string ProbeBody(const model::Endpoint& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"max_tokens", 16},
      {"messages", ProbeMessages(prompt)},
  });
}

}  // namespace

const ProtocolSpec& MessagesSpec() {
  static const ProtocolSpec shape{
      .protocol = model::Protocol::kMessages,
      .name = "messages",
      .endpoint_path = "/messages",
      .attachments = model::AttachmentFormat::kMessagesBlocks,
      .capabilities = {true, true, true, true, false, true, true, false},
      .reply = kReply,
      .probe_body = &ProbeBody,
      .make_provider = &MakeProvider,
      .make_listing = &MakeListing,
      .listing_headers = &ListingHeaders,
  };
  return shape;
}

}  // namespace pu::llm
