// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"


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

std::string ProbeBody(const products::ModelBinding& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"stream_options", {{"include_usage", true}}},
      {"messages", ProbeMessages(prompt)},
  });
}

pu::ChatCompletionsProvider::Config OpenAIConfig(
    const products::ModelBinding& cfg, const products::ProviderContext& context) {
  const products::RouteSpec& route = cfg.Route();
  pu::ChatCompletionsProvider::Config protocol;
  FillProtocolConfig(protocol, cfg, context);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  protocol.frequency_penalty = cfg.frequency_penalty;
  protocol.presence_penalty = cfg.presence_penalty;
  protocol.seed = cfg.seed;
  protocol.top_k = cfg.top_k;
  protocol.usage_shape = route.usage_shape;
  protocol.billing = products::ProductBilling(cfg.product);
  protocol.route = context.route;
  protocol.reasoning_echo = route.reasoning_echo;
  return protocol;
}

std::unique_ptr<pu::LLMProvider> MakeProvider(const products::ModelBinding& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http,
                                              products::ProviderContext context) {
  return std::make_unique<pu::ChatCompletionsProvider>(OpenAIConfig(cfg, context), std::move(http));
}

}  // namespace

const ProtocolSpec& ChatCompletionsSpec() {
  static const ProtocolSpec shape{
      .protocol = products::Protocol::kChatCompletions,
      .name = "chat-completions",
      .endpoint_path = "/chat/completions",
      .auth = core::BearerAuth(),
      .capabilities = {.streaming = true,
                       .tool_calls = true,
                       .image_input = true,
                       .file_input = false,
                       .structured_output = true,
                       .reasoning = true,
                       .usage = true,
                       .server_state = false,
                       .tool_arguments = llm::ToolArgumentsEncoding::kJsonString,
                       .tool_schema_format =
                           ProtocolCapabilities::ToolSchemaFormat::kFunction},
      .reply = kReply,
      .reasoning_wire = {
          .effort_field = "reasoning_effort",
          .effort_encoding = ProtocolSpec::ReasoningWire::EffortEncoding::kNativeWord,
          .supports_budget = false,
      },
      .system_prompt_location = ProtocolSpec::SystemPromptLocation::kInMessages,
      .max_tokens_field = "max_tokens",
      .stop_field = "stop",
      .probe_body = &ProbeBody,
      .make_provider = &MakeProvider,
  };
  return shape;
}

}  // namespace pu::llm
