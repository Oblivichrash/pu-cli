// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"

#include "llm/protocols/responses/provider.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::llm {
namespace {

constexpr std::string_view kContainers[] = {"item", "response", "usage"};

constexpr ReplyShape kReply{.containers = kContainers, .deepening = "item"};

std::unique_ptr<pu::LLMProvider> MakeProvider(const products::ModelBinding& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http,
                                              products::ProviderContext context) {
  ResponsesProvider::Config protocol;
  FillProtocolConfig(protocol, cfg, context);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  protocol.billing = products::ProductBilling(cfg.product);
  protocol.route = context.route;
  return std::make_unique<ResponsesProvider>(std::move(protocol), std::move(http));
}

std::string ProbeBody(const products::ModelBinding& cfg, std::string_view prompt) {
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
      .protocol = products::Protocol::kResponses,
      .name = "responses",
      .endpoint_path = "/responses",
      .auth = core::BearerAuth(),
      .capabilities = {.streaming = true,
                       .tool_calls = true,
                       .image_input = true,
                       .file_input = false,
                       .structured_output = true,
                       .reasoning = true,
                       .usage = true,
                       .server_state = true,
                       .tool_arguments = llm::ToolArgumentsEncoding::kJsonString,
                       .tool_schema_format =
                           ProtocolCapabilities::ToolSchemaFormat::kFlat},
      .reply = kReply,
      .reasoning_wire = {
          .effort_field = "reasoning",
          .effort_encoding = ProtocolSpec::ReasoningWire::EffortEncoding::kObjectEffort,
          .supports_budget = false,
      },
      .system_prompt_location = ProtocolSpec::SystemPromptLocation::kInstructions,
      .max_tokens_field = "max_output_tokens",
      .stop_field = "stop",
      .probe_body = &ProbeBody,
      .make_provider = &MakeProvider,
  };
  return shape;
}

}  // namespace pu::llm
