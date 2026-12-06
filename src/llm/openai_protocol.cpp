// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/openai_protocol.hpp"

#include "pu/llm/projection.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/base.hpp"
#include "pu/core/json.hpp"

#include <boost/json.hpp>
#include <spdlog/spdlog.h>

namespace pu {

namespace {

std::string StreamErrorDetail(const boost::json::value& error) {
  if (error.is_string()) return boost::json::value_to<std::string>(error);
  const std::string message = json::ErrorMessage(error);
  return message.empty() ? boost::json::serialize(error) : message;
}

constexpr llm::ProviderCapabilities kCapabilities{
    .role_naming = llm::RoleNaming::kAsStored,
    .echoes_reasoning = true,
    .reasoning_field = "reasoning_content",
    .allows_content_with_tool_calls = false,
    .tool_arguments = llm::ToolArgumentsEncoding::kJsonString,
    .tool_calls_carry_type = true,
    .sends_tool_name = false,
    .omits_empty_tool_call_id = false,
    .attachments = llm::AttachmentFormat::kChatCompletionsBlocks,
};

}  // namespace

namespace llm {

}  // namespace llm

OpenAIProtocol::OpenAIProtocol(const Config& config, std::shared_ptr<pu::http::HttpClient> http)
    : StreamingProvider(config.address, config.endpoint_path, config.api_key, std::move(http), config.request_style), config_(config) {}

void OpenAIProtocol::ResetTurnState() {
  pending_tools_.clear();
  refusal_.clear();
  reply_choice_index_ = -1;
  reported_extra_choice_ = false;
}

std::string OpenAIProtocol::BuildRequest(const ChatRequest& request) const {
  const std::span<const ChatMessage> history = request.history;
  const std::span<const ToolDefinition> tools = request.tools;

  boost::json::value req = {
      {"model", config_.model},
      {"stream", true},
      {"stream_options", {{"include_usage", true}}},
      {"temperature", config_.temperature},
  };
  if (config_.max_tokens) req.as_object()["max_tokens"] = *config_.max_tokens;
  // Sampling knobs are sent only when a config named one. Pinning a default here would
  // narrow a product whose own default is not the same number, and nothing in this tree
  // chose it.
  if (config_.top_p) req.as_object()["top_p"] = *config_.top_p;
  if (config_.seed) req.as_object()["seed"] = *config_.seed;
  if (!config_.stop.empty()) req.as_object()["stop"] = boost::json::value_from(config_.stop);
  // A schema turns the reply into a contract the vendor enforces, so a malformed argument
  // is refused rather than parsed and discovered later. `strict` is stated because the
  // field is what makes a vendor check it rather than merely prefer it.
  if (config_.response_schema) {
    req.as_object()["response_format"] = boost::json::value{
        {"type", "json_schema"},
        {"json_schema", {{"name", "reply"}, {"schema", *config_.response_schema}, {"strict", true}}},
    };
  }

  if (config_.thinking == ThinkingLevel::kNone) {
    boost::json::value extra_body = {{"thinking", {{"type", "disabled"}}}};
    req.as_object()["extra_body"] = extra_body;
  } else if (config_.thinking != ThinkingLevel::kServerDefault) {
    req.as_object()["reasoning_effort"] = ThinkingLevelName(config_.thinking);
  }

  req.as_object()["messages"] = llm::ProjectMessages(history, kCapabilities, PayloadForTurn());

  if (!tools.empty()) {
    boost::json::array tools_json;
    for (const auto& tool : tools) {
      boost::json::value function_obj = {{"name", tool.name},
                                         {"description", tool.description},
                                         {"parameters", tool.Parameters()}};

      tools_json.push_back(boost::json::value{{"type", "function"}, {"function", function_obj}});
    }
    req.as_object()["tools"] = tools_json;
  }
  return boost::json::serialize(req);
}

void OpenAIProtocol::HandleJsonToken(const boost::json::value& j, const ChatRequest& request) {
  // The top-level names this reads, kept beside the reads themselves so a name added to
  // the protocol has to pass them to go unnoticed. `done` is this protocol's own sentinel, and the
  // three names after it are the chunk's identity -- present on every frame of every
  // OpenAI-compatible stream, saying which completion and which kind of object this is. They
  // are listed because they arrive always, and a warning that fires on every turn is a warning
  // nobody reads; a field that only some vendors send still has no entry here.
  static constexpr std::string_view kReadKeys[] = {
      "error", "choices", "usage", "model", "done", "id", "object", "created",
  };
  NoteUnreadFields(j, kReadKeys);

  if (json::HasKey(j, "error")) {
    throw GenericError("provider error: " + StreamErrorDetail(j.at("error")));
  }

  bool is_final = false;
  if (json::HasKey(j, "done") && boost::json::value_to<bool>(j.at("done"))) is_final = true;

  if (json::HasKey(j, "choices") && j.at("choices").is_array()) {
    for (const boost::json::value& choice : j.at("choices").as_array()) {
      if (!choice.is_object()) continue;

      const int index = json::ValueOrDefault<int>(choice, "index", 0);
      if (reply_choice_index_ < 0) reply_choice_index_ = index;
      if (index != reply_choice_index_) {
        if (!reported_extra_choice_) {
          reported_extra_choice_ = true;
          spdlog::debug("Ignoring completion index {}: the request asked for one", index);
        }
        continue;
      }

      const boost::json::value* piece = nullptr;
      if (json::HasKey(choice, "delta")) {
        piece = &choice.at("delta");
      } else if (json::HasKey(choice, "message")) {
        piece = &choice.at("message");
      }

      if (piece != nullptr && piece->is_object()) {
        AppendContent(
            json::ValueOrDefault<std::string>(*piece, config_.shape.content_field, ""), request);

        const std::string refusal =
            json::ValueOrDefault<std::string>(*piece, config_.shape.refusal_field, "");
        if (!refusal.empty()) refusal_ += refusal;

        const std::string_view reasoning_field = config_.shape.reasoning_field;
        if (!reasoning_field.empty() && json::HasKey(*piece, reasoning_field) &&
            piece->at(reasoning_field).is_string()) {
          AppendReasoning(boost::json::value_to<std::string>(piece->at(reasoning_field)), request);
        }

        if (json::HasKey(*piece, "tool_calls") && piece->at("tool_calls").is_array()) {
          for (const auto& tc : piece->at("tool_calls").as_array()) {
            if (!tc.is_object()) continue;
            const std::string id = json::ValueOrDefault<std::string>(tc, "id", "");
            if (!id.empty() || pending_tools_.empty()) pending_tools_.emplace_back();
            ToolCallAccumulator& acc = pending_tools_.back();
            if (!id.empty()) acc.id = id;
            if (json::HasKey(tc, "function") && tc.at("function").is_object()) {
              auto name = json::ValueOrDefault<std::string>(tc.at("function"), "name", "");
              if (!name.empty()) acc.name = name;
              acc.arguments +=
                  json::ValueOrDefault<std::string>(tc.at("function"), "arguments", "");
            }
          }
        }
      }

      const std::string_view finish_field = config_.shape.finish_reason_field;
      if (!finish_field.empty() && json::HasKey(choice, finish_field) &&
          choice.at(finish_field).is_string()) {
        acc_.finish_reason = boost::json::value_to<std::string>(choice.at(finish_field));
      }
    }
  }

  const llm::ResponseShape& shape = config_.shape;
  if (!shape.usage_field.empty() && json::HasKey(j, shape.usage_field) &&
      j.at(shape.usage_field).is_object()) {
    const boost::json::value& usage = j.at(shape.usage_field);
    TokenUsage counted;
    counted.prompt_tokens = json::ValueOrDefault<int>(usage, shape.prompt_tokens_field, 0);
    counted.completion_tokens = json::ValueOrDefault<int>(usage, shape.completion_tokens_field, 0);
    if (!shape.total_tokens_field.empty()) {
      counted.total_tokens = json::ValueOrDefault<int>(usage, shape.total_tokens_field, 0);
    }
    // The cached prompt is named in the nested OpenAI field by one vendor and at the
    // top level by another; both carry the same count.
    if (!shape.cached_tokens_parent.empty() && json::HasKey(usage, shape.cached_tokens_parent)) {
      counted.cached_tokens = json::ValueOrDefault<int>(usage.at(shape.cached_tokens_parent),
                                                        shape.cached_tokens_nested_field, 0);
    }
    if (counted.cached_tokens == 0 && !shape.cached_tokens_top_level_field.empty()) {
      counted.cached_tokens =
          json::ValueOrDefault<int>(usage, shape.cached_tokens_top_level_field, 0);
    }
    // The product says which field carries a price, if it carries one at all. Two products
    // share this parser and only one reports a price; reading a name that is not there would
    // turn "this product says nothing" into "this call was free".
    if (config_.billing.kind == model::BillingKind::kReported &&
        !config_.billing.field.empty()) {
      if (json::HasKey(usage, config_.billing.field)) {
        const boost::json::value& price = usage.at(config_.billing.field);
        if (price.is_number()) {
          counted.cost = Cost{price.to_number<double>(), std::string(config_.billing.unit)};
        } else {
          // Present but not a number is a shape change, and the shapes already report those.
          spdlog::warn("usage.{} is not a number; the price it carries is unread",
                       std::string(config_.billing.field));
        }
      }
    }
    acc_.usage = counted;
    acc_.raw_usage = usage;
  }

  if (json::HasKey(j, "model") && j.at("model").is_string()) {
    acc_.response_model = boost::json::value_to<std::string>(j.at("model"));
  }

  if (is_final) FlushPendingToolCalls(request);
}

void OpenAIProtocol::FlushPendingToolCalls(const ChatRequest& request) {
  for (ToolCallAccumulator& acc : pending_tools_) {
    ToolCall call;
    call.id = acc.id;
    call.name = acc.name;
    if (!acc.arguments.empty()) {
      if (std::optional<boost::json::value> parsed = json::TryParse(acc.arguments)) {
        call.arguments = std::move(*parsed);
      } else {
        // The cap that ended the reply is what left the arguments half written, so
        // the call never finished; keeping the fragment would run a tool on a
        // truncated argument. An endpoint that answers with something other than JSON
        // is a different thing, and its text is kept as it stands.
        if (acc_.finish_reason == "length") {
          throw GenericError("tool call '" + acc.name + "' was cut off by the output token cap");
        }
        call.arguments = acc.arguments;
      }
    }
    AppendToolCall(std::move(call), request);
  }
  pending_tools_.clear();
}

void OpenAIProtocol::ParseData(std::string_view event, std::string_view data,
                               const ChatRequest& request) {
  // The event name is not read: OpenAI names its frames nothing that the payload does not
  // already state, and a `type` that repeated the name would be a second copy of it.
  (void)event;
  // What arrives is one event's payload: the blank-line framing, the `data:` prefix and the
  // joining of a payload split over several lines are the format's, and `core::SseParser`
  // does them. The sentinel is handled by the caller that owns the stream's end.
  if (data.empty()) return;

  const std::optional<boost::json::value> j = json::TryParse(data);
  if (!j) {
    // A frame that does not parse is one frame lost, not the turn: the reply so far stands
    // and the stream carries on.
    spdlog::warn("Skipping invalid JSON line");
    return;
  }
  HandleJsonToken(*j, request);
}

void OpenAIProtocol::FinishStream(const ChatRequest& request) {
  FlushPendingToolCalls(request);

  // A refusal that arrived beside content is still the provider's own report on the
  // turn, so it follows the reply rather than being dropped with the empty-content case.
  if (!refusal_.empty()) {
    if (!acc_.content.empty()) acc_.content += "\n";
    acc_.content += std::move(refusal_);
  }
}

}  // namespace pu
