// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/provider_error.hpp"
#include <system_error>
#include "llm/protocols/ollama_native/provider.hpp"
#include "pu/llm/protocol_spec.hpp"

#include "pu/llm/projection.hpp"
#include "pu/core/platform.hpp"

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

#include <spdlog/spdlog.h>

namespace pu {
using namespace llm;

namespace {

constexpr llm::ProviderCapabilities kCapabilities{
    .role_naming = llm::RoleNaming::kKnownRolesOnly,
    .reasoning_field = "thinking",
    .allows_content_with_tool_calls = true,
    .tool_arguments = llm::ToolArgumentsEncoding::kJsonObject,
    .tool_calls_carry_type = false,
    .sends_tool_name = true,
    .omits_empty_tool_call_id = true,
    .attachments = llm::ProjectionFormat::kOllamaNativeImages,
};

}  // namespace

OllamaNativeProvider::OllamaNativeProvider(Config config, std::shared_ptr<pu::http::HttpClient> http)
    : StreamingProvider(config.address, std::string(llm::ProtocolSpecFor(config.protocol).endpoint_path), config.api_key, std::move(http), config.request_style, config.auth),
      config_(std::move(config)) {}

std::string OllamaNativeProvider::BuildRequest(const ChatRequest& request) const {
  const std::span<const ChatMessage> history = request.history;
  const std::span<const ToolDefinition> tools = request.tools;

  boost::json::value req = {
      {"model", config_.model},
      {"stream", true},
      {"keep_alive", config_.keep_alive},
  };
  boost::json::object& options =
      req.as_object().emplace("options", boost::json::object{}).first->value().as_object();
  if (config_.temperature) options["temperature"] = *config_.temperature;

  const auto& wire = ProtocolSpecFor(config_.protocol);
  const auto& reasoning_wire = wire.reasoning_wire;
  if (config_.reasoning.kind == products::NativeReasoning::Kind::kEffort) {
    if (reasoning_wire.effort_field.empty()) {
      throw std::system_error{core::provider_errc::not_supported,
                              "this protocol does not carry a reasoning effort"};
    }
    switch (reasoning_wire.effort_encoding) {
      case ProtocolSpec::ReasoningWire::EffortEncoding::kFalseForOff:
        if (config_.reasoning.effort == products::ReasoningEffort::kOff) {
          req.as_object()[std::string(reasoning_wire.effort_field)] = false;
        } else {
          req.as_object()[std::string(reasoning_wire.effort_field)] =
              config_.reasoning.native_word;
        }
        break;
      default:
        break;
    }
  } else if (config_.reasoning.kind == products::NativeReasoning::Kind::kBudget) {
    if (!reasoning_wire.supports_budget) {
      throw std::system_error{core::provider_errc::not_supported,
                              "this protocol does not carry a reasoning budget"};
    }
  }

  if (config_.top_p) options["top_p"] = *config_.top_p;
  if (config_.seed) options["seed"] = *config_.seed;
  if (!config_.stop.empty()) options[std::string(wire.stop_field)] =
      boost::json::value_from(config_.stop);

  const auto& wire_caps = ProtocolSpecFor(config_.protocol).capabilities;
  auto caps = kCapabilities;
  caps.tool_arguments = wire_caps.tool_arguments;
  const llm::ReasoningEcho echo{config_.reasoning_echo.Echoes(!tools.empty()),
                               config_.reasoning_echo.tool_call_fallback};
  req.as_object()["messages"] = llm::ProjectMessages(history, caps, PayloadForTurn(), echo);

  if (!tools.empty()) {
    boost::json::array tools_json;
    for (const auto& tool : tools) {
      boost::json::value function_obj = {{"name", tool.name},
                                         {"description", tool.description},
                                         {"parameters", tool.Parameters()}};
      boost::json::value entry;
      if (wire_caps.tool_schema_format ==
          ProtocolCapabilities::ToolSchemaFormat::kInputSchema) {
        entry = boost::json::value{
            {"name", tool.name}, {"description", tool.description},
            {"input_schema", tool.Parameters()}};
      } else {
        entry = boost::json::value{{"type", "function"}, {"function", function_obj}};
      }
      tools_json.push_back(std::move(entry));
    }
    req.as_object()["tools"] = tools_json;
  }
  return boost::json::serialize(req);
}

void OllamaNativeProvider::HandleJsonToken(const boost::json::value& j, const ChatRequest& request) {
  if (json::HasKey(j, "error")) {
    const std::string detail = json::ErrorMessage(j);
    if (!detail.empty()) throw std::system_error{core::provider_errc::provider_refused, "provider error: " + detail};
  }

  if (json::HasKey(j, "message")) {
    const auto& msg = j.at("message");
    if (json::HasKey(msg, "content") && msg.at("content").is_string()) {
      AppendContent(boost::json::value_to<std::string>(msg.at("content")), request);
    }

    if (json::HasKey(msg, "thinking") && msg.at("thinking").is_string()) {
      AppendReasoning(boost::json::value_to<std::string>(msg.at("thinking")), request);
    }

    if (json::HasKey(msg, "tool_calls") && msg.at("tool_calls").is_array()) {
      for (const auto& tc : msg.at("tool_calls").as_array()) {
        if (!json::HasKey(tc, "function")) continue;
        std::string tool_name = json::ValueOrDefault<std::string>(tc.at("function"), "name", "");
        if (tool_name.empty()) continue;

        ToolCall call;
        if (json::HasKey(tc, "id") && tc.at("id").is_string()) {
          call.id = boost::json::value_to<std::string>(tc.at("id"));
        }
        call.name = tool_name;
        if (json::HasKey(tc.at("function"), "arguments")) {
          const auto& args = tc.at("function").at("arguments");
          if (args.is_string()) {
            std::optional<boost::json::value> parsed =
                json::TryParse(boost::json::value_to<std::string>(args));
            if (parsed) {
              call.arguments = std::move(*parsed);
            } else {
              spdlog::debug("Keeping non-JSON tool arguments as-is");
              call.arguments = args;
            }
          } else if (args.is_object() || args.is_array()) {
            call.arguments = args;
          }
        }
        AppendToolCall(std::move(call));
      }
    }
  }

  if (json::HasKey(j, "prompt_eval_count") || json::HasKey(j, "eval_count")) {
    acc_.usage = TokenUsage{};
    acc_.usage->prompt_tokens = json::ValueOrDefault<int>(j, "prompt_eval_count", 0);
    acc_.usage->completion_tokens = json::ValueOrDefault<int>(j, "eval_count", 0);
    acc_.usage->total_tokens = json::ValueOrDefault<int>(j, "total_tokens", 0);
    acc_.usage->cached_tokens = json::ValueOrDefault<int>(j, "prompt_eval_cached_count", 0);
  }

  if (json::HasKey(j, "done_reason") && j.at("done_reason").is_string()) {
    acc_.finish_reason = boost::json::value_to<std::string>(j.at("done_reason"));
  }

  if (json::HasKey(j, "model") && j.at("model").is_string()) {
    acc_.response_model = boost::json::value_to<std::string>(j.at("model"));
  }

  NoteUnreadKeys(j, "", {"error", "message", "done", "done_reason", "prompt_eval_count",
                         "eval_count", "total_tokens", "prompt_eval_cached_count", "model"});
  if (json::HasKey(j, "message") && j.at("message").is_object()) {
    NoteUnreadKeys(j.at("message"), "message", {"content", "thinking", "tool_calls", "role"});
  }
}

void OllamaNativeProvider::ParseData(std::string_view event, std::string_view data,
                               const ChatRequest& request) {
  (void)event;
  if (text::Trim(data).empty()) return;

  const std::optional<boost::json::value> j = json::TryParse(data);
  if (!j) {
    spdlog::warn("Skipping an unreadable line: {}",
                 text::CollapseWhitespace(std::string(data.substr(0, 200))));
    return;
  }
  HandleJsonToken(*j, request);
}

}  // namespace pu
