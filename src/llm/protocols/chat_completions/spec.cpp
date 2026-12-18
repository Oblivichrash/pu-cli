// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"


#include "pu/llm/model_listing.hpp"
#include "llm/protocols/chat_completions/provider.hpp"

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

std::unique_ptr<pu::llm::ModelLister> MakeListing() { return std::make_unique<OpenAICompatibleModelLister>(); }

std::vector<std::string> NoListingHeaders() { return {}; }

std::string ProbeBody(const model::ModelBinding& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"stream_options", {{"include_usage", true}}},
      {"messages", ProbeMessages(prompt)},
  });
}

pu::ChatCompletionsProvider::Config OpenAIConfig(
    const model::ModelBinding& cfg, const std::shared_ptr<pu::http::HttpClient>& http) {
  const model::RouteSpec& route = cfg.Route();
  pu::ChatCompletionsProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  protocol.seed = cfg.seed;
  protocol.usage_shape = route.usage_shape;
  protocol.billing = route.billing;
  protocol.normalize_request = route.normalize_request;
  if (route.supported_efforts != nullptr) {
    protocol.supported_efforts = route.supported_efforts(cfg, http);
  }
  protocol.normalize_reasoning = route.normalize_reasoning;
  protocol.business_kind = route.business_kind;
  return protocol;
}

std::unique_ptr<pu::LLMProvider> MakeProvider(const model::ModelBinding& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http) {
  return std::make_unique<pu::ChatCompletionsProvider>(OpenAIConfig(cfg, http), std::move(http));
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
