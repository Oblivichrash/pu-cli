// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"

#include "llm/protocols/responses/provider.hpp"
#include "pu/llm/model_listing.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::llm {
namespace {

constexpr std::string_view kContainers[] = {"item", "response", "usage"};

constexpr ReplyShape kReply{.containers = kContainers, .deepening = "item"};

std::unique_ptr<pu::LLMProvider> MakeProvider(const model::ModelBinding& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http) {
  ResponsesProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  protocol.billing = cfg.Route().billing;
  return std::make_unique<ResponsesProvider>(std::move(protocol), std::move(http));
}

std::unique_ptr<pu::llm::ModelLister> MakeListing() { return std::make_unique<OpenAICompatibleModelLister>(); }

std::vector<std::string> NoListingHeaders() { return {}; }

std::string ProbeBody(const model::ModelBinding& cfg, std::string_view prompt) {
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
