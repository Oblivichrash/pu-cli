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

std::unique_ptr<pu::LLMProvider> MakeProvider(const products::ModelBinding& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http,
                                              products::ProviderContext context) {
  MessagesProvider::Config protocol;
  FillProtocolConfig(protocol, cfg, context);
  protocol.max_tokens = cfg.max_tokens.value_or(protocol.max_tokens);
  return std::make_unique<MessagesProvider>(std::move(protocol), std::move(http));
}

std::string ProbeBody(const products::ModelBinding& cfg, std::string_view prompt) {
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
      .protocol = products::Protocol::kMessages,
      .name = "messages",
      .endpoint_path = "/messages",
      .auth = AnthropicAuth(),
      .capabilities = {.streaming = true,
                       .tool_calls = true,
                       .image_input = true,
                       .file_input = true,
                       .structured_output = false,
                       .reasoning = true,
                       .usage = true,
                       .server_state = false,
                       .tool_arguments = llm::ToolArgumentsEncoding::kJsonObject,
                       .tool_schema_format =
                           ProtocolCapabilities::ToolSchemaFormat::kInputSchema},
      .reply = kReply,
      .reasoning_wire = {
          .effort_field = {},
          .effort_encoding = ProtocolSpec::ReasoningWire::EffortEncoding::kNativeWord,
          .supports_budget = true,
      },
      .system_prompt_location = ProtocolSpec::SystemPromptLocation::kTopLevel,
      .max_tokens_field = "max_tokens",
      .stop_field = "stop_sequences",
      .probe_body = &ProbeBody,
      .make_provider = &MakeProvider,
  };
  return shape;
}

}  // namespace pu::llm
