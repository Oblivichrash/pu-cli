// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"

#include "llm/protocols/messages/provider.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::llm {
namespace {

constexpr std::string_view kContainers[] = {"message", "delta", "content_block", "usage", "error"};

constexpr ReplyShape kReply{.containers = kContainers};

std::unique_ptr<pu::LLMProvider> MakeProvider(const model::ModelBinding& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http) {
  MessagesProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens.value_or(protocol.max_tokens);
  return std::make_unique<MessagesProvider>(std::move(protocol), std::move(http));
}

std::unique_ptr<pu::llm::ModelLister> MakeListing() { return std::make_unique<MessagesModelLister>(); }

std::vector<std::string> ListingHeaders() {
  return {std::string("anthropic-version: ") + MessagesProvider::kApiVersion};
}

std::string ProbeBody(const model::ModelBinding& cfg, std::string_view prompt) {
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
