// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"

#include "llm/protocols/ollama_native/provider.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::llm {
namespace {

constexpr std::string_view kContainers[] = {"message"};

constexpr ReplyShape kReply{.containers = kContainers};

std::unique_ptr<pu::LLMProvider> MakeProvider(const products::ModelBinding& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http,
                                              products::ProviderContext context) {
  OllamaNativeProvider::Config protocol;
  FillProtocolConfig(protocol, cfg, context);
  protocol.seed = cfg.seed;
  protocol.reasoning_echo = cfg.Route().reasoning_echo;
  return std::make_unique<OllamaNativeProvider>(std::move(protocol), std::move(http));
}

std::string ProbeBody(const products::ModelBinding& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"messages", ProbeMessages(prompt)},
  });
}

}  // namespace

const ProtocolSpec& OllamaNativeSpec() {
  static const ProtocolSpec shape{
      .protocol = products::Protocol::kOllamaNative,
      .name = "ollama-native",
      .endpoint_path = "/api/chat",
      .auth = core::BearerAuth(),
      .capabilities = {.streaming = true,
                       .tool_calls = true,
                       .image_input = true,
                       .file_input = false,
                       .structured_output = false,
                       .reasoning = true,
                       .usage = true,
                       .server_state = false,
                       .tool_arguments = llm::ToolArgumentsEncoding::kJsonObject,
                       .tool_schema_format =
                           ProtocolCapabilities::ToolSchemaFormat::kFunction},
      .reply = kReply,
      .reasoning_wire = {
          .effort_field = "think",
          .effort_encoding = ProtocolSpec::ReasoningWire::EffortEncoding::kFalseForOff,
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
