// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/provider_error.hpp"
#include <system_error>
#include "llm/protocols/chat_completions/provider.hpp"
#include "pu/llm/protocol_spec.hpp"

#include "pu/core/text.hpp"

#include "pu/llm/projection.hpp"
#include "pu/core/platform.hpp"

#include "pu/core/json.hpp"
#include "llm/tool_argument_parser.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <set>

namespace pu {
using namespace llm;

namespace {

std::string StreamErrorDetail(const boost::json::value& error) {
  if (error.is_string()) return boost::json::value_to<std::string>(error);
  const std::string message = json::ErrorMessage(error);
  return message.empty() ? boost::json::serialize(error) : message;
}

constexpr llm::ProviderCapabilities kCapabilities{
    .role_naming = llm::RoleNaming::kAsStored,
    .reasoning_field = "reasoning_content",
    .allows_content_with_tool_calls = false,
    .tool_arguments = llm::ToolArgumentsEncoding::kJsonString,
    .tool_calls_carry_type = true,
    .sends_tool_name = false,
    .omits_empty_tool_call_id = false,
    .attachments = llm::ProjectionFormat::kChatCompletionsBlocks,
};

int CachedTokens(const boost::json::value& usage, const products::UsageShape& shape) {
  int counted = 0;
  bool found = false;
  for (const products::UsageFieldPath& path : shape.cached_token_fields) {
    const boost::json::value* source = &usage;
    if (!path.parent.empty()) {
      const boost::json::object* object = usage.if_object();
      if (object == nullptr) continue;
      const auto parent = object->find(path.parent);
      if (parent == object->end() || !parent->value().is_object()) continue;
      source = &parent->value();
    }
    const boost::json::object* object = source->if_object();
    if (object == nullptr) continue;
    const auto field = object->find(path.field);
    if (field == object->end() || field->value().is_null()) continue;
    const int value = json::ValueOrDefault<int>(*source, path.field, 0);
    if (!found || value > 0) {
      counted = value;
      found = true;
    }
    if (value > 0) break;
  }
  return counted;
}

}  // namespace

namespace llm {

}  // namespace llm

ChatCompletionsProvider::ChatCompletionsProvider(const Config& config, std::shared_ptr<pu::http::HttpClient> http)
    : StreamingProvider(config.address, std::string(llm::ProtocolSpecFor(config.protocol).endpoint_path), config.api_key, std::move(http), config.request_style, config.auth), config_(config) {}

void ChatCompletionsProvider::ResetTurnState() {
  pending_tools_.clear();
  pending_tool_indexes_.clear();
  pending_tool_ids_.clear();
  saw_done_ = false;
  refusal_.clear();
  reply_choice_index_ = -1;
  reported_extra_choice_ = false;
}

void ChatCompletionsProvider::StreamSentinel() { saw_done_ = true; }

int ChatCompletionsProvider::NextToolSortKey() const {
  for (int key = 0;; ++key) {
    if (std::none_of(pending_tools_.begin(), pending_tools_.end(),
                     [&](const ToolCallAccumulator& tool) { return tool.sort_key == key; })) {
      return key;
    }
  }
}

std::size_t ChatCompletionsProvider::ToolSlot(const boost::json::value& call) {
  if (json::HasKey(call, "index") && call.at("index").is_number()) {
    const int index = json::ValueOrDefault<int>(call, "index", 0);
    if (const auto found = pending_tool_indexes_.find(index);
        found != pending_tool_indexes_.end()) {
      return found->second;
    }
    const std::size_t slot = pending_tools_.size();
    pending_tools_.push_back({index, index, {}, {}, {}});
    pending_tool_indexes_.emplace(index, slot);
    return slot;
  }

  const std::string id = json::ValueOrDefault<std::string>(call, "id", "");
  if (!id.empty()) {
    if (const auto found = pending_tool_ids_.find(id); found != pending_tool_ids_.end()) {
      return found->second;
    }
    const std::size_t slot = pending_tools_.size();
    pending_tools_.push_back({NextToolSortKey(), std::nullopt, id, {}, {}});
    pending_tool_ids_.emplace(id, slot);
    return slot;
  }

  if (!pending_tools_.empty()) return pending_tools_.size() - 1;
  const std::size_t slot = pending_tools_.size();
  pending_tools_.push_back({NextToolSortKey(), std::nullopt, {}, {}, {}});
  return slot;
}

std::string ChatCompletionsProvider::BuildRequest(const ChatRequest& request) const {
  const std::span<const ChatMessage> history = request.history;
  const std::span<const ToolDefinition> tools = request.tools;

  const auto& wire = ProtocolSpecFor(config_.protocol);
  boost::json::value req = {
      {"model", config_.model},
      {"stream", true},
      {"stream_options", {{"include_usage", true}}},
  };
  if (config_.temperature) req.as_object()["temperature"] = *config_.temperature;
  if (config_.max_tokens) req.as_object()[std::string(wire.max_tokens_field)] = *config_.max_tokens;
  if (config_.top_p) req.as_object()["top_p"] = *config_.top_p;
  if (config_.frequency_penalty) req.as_object()["frequency_penalty"] = *config_.frequency_penalty;
  if (config_.presence_penalty) req.as_object()["presence_penalty"] = *config_.presence_penalty;
  if (config_.seed) req.as_object()["seed"] = *config_.seed;
  if (config_.top_k) req.as_object()["top_k"] = *config_.top_k;
  if (!config_.stop.empty()) req.as_object()[std::string(wire.stop_field)] =
      boost::json::value_from(config_.stop);
  if (config_.response_schema) {
    req.as_object()["response_format"] = boost::json::value{
        {"type", "json_schema"},
        {"json_schema", {{"name", "reply"}, {"schema", *config_.response_schema}, {"strict", true}}},
    };
  }

  const auto& reasoning_wire =
      ProtocolSpecFor(config_.protocol).reasoning_wire;
  if (config_.reasoning.kind == products::NativeReasoning::Kind::kEffort) {
    if (reasoning_wire.effort_field.empty()) {
      throw std::system_error{core::provider_errc::not_supported,
                              "this protocol does not carry a reasoning effort"};
    }
    switch (reasoning_wire.effort_encoding) {
      case ProtocolSpec::ReasoningWire::EffortEncoding::kNativeWord:
        req.as_object()[std::string(reasoning_wire.effort_field)] =
            config_.reasoning.native_word;
        break;
      case ProtocolSpec::ReasoningWire::EffortEncoding::kFalseForOff:
        if (config_.reasoning.effort == products::ReasoningEffort::kOff) {
          req.as_object()[std::string(reasoning_wire.effort_field)] = false;
        } else {
          req.as_object()[std::string(reasoning_wire.effort_field)] =
              config_.reasoning.native_word;
        }
        break;
      case ProtocolSpec::ReasoningWire::EffortEncoding::kObjectEffort:
        req.as_object()[std::string(reasoning_wire.effort_field)] =
            boost::json::value{{"effort", config_.reasoning.native_word}};
        break;
    }
  } else if (config_.reasoning.kind == products::NativeReasoning::Kind::kBudget) {
    if (!reasoning_wire.supports_budget) {
      throw std::system_error{core::provider_errc::not_supported,
                              "this protocol does not carry a reasoning budget"};
    }
  }

  const auto& wire_caps = ProtocolSpecFor(config_.protocol).capabilities;
  auto caps = kCapabilities;
  caps.tool_arguments = wire_caps.tool_arguments;
  // Only a tool-carrying request is refused over the field; elsewhere the echo
  // would be body size alone.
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
  if (config_.route) config_.route->AdaptWireRequest(req);
  return boost::json::serialize(req);
}

void ChatCompletionsProvider::HandleJsonToken(const boost::json::value& j, const ChatRequest& request) {
  if (saw_done_) return;
  if (json::HasKey(j, "error")) {
    
    throw std::system_error{core::provider_errc::provider_refused, "provider error: " + StreamErrorDetail(j.at("error"))};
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
          // Chat-completions reasoning fields are plain streaming text with no
          // boundary marker, so they stay in one block for the whole reply.
          AppendReasoning(boost::json::value_to<std::string>(piece->at(reasoning_field)), request,
                          false);
        }

        NoteUnreadKeys(*piece, "delta",
                       {"role", config_.shape.content_field, config_.shape.refusal_field,
                        config_.shape.reasoning_field, "tool_calls"});

        if (json::HasKey(*piece, "tool_calls") && piece->at("tool_calls").is_array()) {
          for (const auto& tc : piece->at("tool_calls").as_array()) {
            if (!tc.is_object()) continue;
            const std::size_t slot = ToolSlot(tc);
            ToolCallAccumulator& acc = pending_tools_[slot];
            if (const std::string id = json::ValueOrDefault<std::string>(tc, "id", "");
                !id.empty()) {
              acc.id = id;
              pending_tool_ids_[id] = slot;
            }
            if (json::HasKey(tc, "function") && tc.at("function").is_object()) {
              const auto name = json::ValueOrDefault<std::string>(tc.at("function"), "name", "");
              if (acc.name.empty() && !name.empty()) acc.name = name;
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
        static constexpr std::string_view kKnown[] = {"stop", "length", "content_filter",
                                                      "tool_calls", "function_call"};
        if (std::none_of(std::begin(kKnown), std::end(kKnown),
                         [&](std::string_view known) { return acc_.finish_reason == known; })) {
          NoteUnread("choice.finish_reason", choice.at(finish_field));
        }
      }
    }
  }

  const products::UsageShape& usage_shape = config_.usage_shape;
  if (!usage_shape.usage_field.empty() && json::HasKey(j, usage_shape.usage_field) &&
      j.at(usage_shape.usage_field).is_object()) {
    const boost::json::value& usage = j.at(usage_shape.usage_field);
    TokenUsage counted;
    counted.prompt_tokens = json::ValueOrDefault<int>(usage, usage_shape.prompt_tokens_field, 0);
    counted.completion_tokens =
        json::ValueOrDefault<int>(usage, usage_shape.completion_tokens_field, 0);
    if (!usage_shape.reasoning_tokens_parent.empty() &&
        json::HasKey(usage, usage_shape.reasoning_tokens_parent) &&
        usage.at(usage_shape.reasoning_tokens_parent).is_object()) {
      counted.reasoning_tokens = json::OptionalOrDefault<int>(
          usage.at(usage_shape.reasoning_tokens_parent), usage_shape.reasoning_tokens_field);
    }
    if (!usage_shape.total_tokens_field.empty()) {
      counted.total_tokens = json::ValueOrDefault<int>(usage, usage_shape.total_tokens_field, 0);
    }
    counted.cached_tokens = CachedTokens(usage, usage_shape);

    std::vector<std::string_view> known{
        usage_shape.prompt_tokens_field,
        usage_shape.completion_tokens_field,
        usage_shape.total_tokens_field,
        usage_shape.reasoning_tokens_parent,
    };
    for (const products::UsageFieldPath& path : usage_shape.cached_token_fields) {
      known.push_back(path.parent.empty() ? path.field : path.parent);
    }
    if (!config_.billing.field.empty()) known.push_back(config_.billing.field);
    NoteUnreadKeys(usage, "usage", known);

    std::set<std::string_view> nested_parents;
    if (!usage_shape.reasoning_tokens_parent.empty()) {
      nested_parents.insert(usage_shape.reasoning_tokens_parent);
    }
    for (const products::UsageFieldPath& path : usage_shape.cached_token_fields) {
      if (!path.parent.empty()) nested_parents.insert(path.parent);
    }
    for (const std::string_view parent : nested_parents) {
      if (!json::HasKey(usage, parent) || !usage.at(parent).is_object()) continue;
      std::vector<std::string_view> nested;
      for (const products::UsageFieldPath& candidate : usage_shape.cached_token_fields) {
        if (candidate.parent == parent) nested.push_back(candidate.field);
      }
      if (parent == usage_shape.reasoning_tokens_parent) {
        nested.push_back(usage_shape.reasoning_tokens_field);
      }
      NoteUnreadKeys(usage.at(parent), std::string("usage.") + std::string(parent), nested);
    }

    if (config_.billing.kind == products::BillingKind::kReported &&
        !config_.billing.field.empty()) {
      if (json::HasKey(usage, config_.billing.field)) {
        const boost::json::value& price = usage.at(config_.billing.field);
        if (price.is_number()) {
          counted.cost = Cost{price.to_number<double>(), std::string(config_.billing.unit)};
        } else {
          spdlog::warn("usage.{} is not a number; the price it carries is unread",
                       std::string(config_.billing.field));
        }
      }
    }
    acc_.usage = counted;
  }

  if (json::HasKey(j, "model") && j.at("model").is_string()) {
    acc_.response_model = boost::json::value_to<std::string>(j.at("model"));
  }

  NoteUnreadKeys(j, "", {"choices", config_.usage_shape.usage_field, "model", "id", "created",
                         "object", "system_fingerprint", "service_tier", "done", "error"});

  if (is_final) FlushPendingToolCalls();
}

void ChatCompletionsProvider::FlushPendingToolCalls() {
  std::stable_sort(pending_tools_.begin(), pending_tools_.end(),
                   [](const ToolCallAccumulator& left, const ToolCallAccumulator& right) {
                     return left.sort_key < right.sort_key;
                   });
  for (ToolCallAccumulator& acc : pending_tools_) {
    ToolCall call;
    call.id = acc.id;
    call.name = acc.name;
    // acc.arguments is always an accumulated string, never a JSON object;
    // kObject branch is unreachable here but kept for responses route compatibility.
    const ToolArgumentsParseResult parsed = ParseToolArguments(acc.arguments);
    switch (parsed.kind) {
      case ToolArgumentsKind::kParsedJson:
        call.arguments = std::move(parsed.value);
        break;
      case ToolArgumentsKind::kRawString:
        if (acc_.finish_reason == "length") {
          throw std::system_error{core::provider_errc::incomplete_tool_call, "tool call '" + acc.name + "' was cut off by the output token cap"};
        }
        if (!saw_done_) {
          spdlog::warn("Dropping truncated tool call '{}' because the stream ended without [DONE]", acc.name);
          continue;
        }
        call.arguments = parsed.raw;
        break;
      case ToolArgumentsKind::kObject:
      case ToolArgumentsKind::kInvalid:
        break;
    }
    AppendToolCall(std::move(call));
  }
  pending_tools_.clear();
  pending_tool_indexes_.clear();
  pending_tool_ids_.clear();
}

void ChatCompletionsProvider::ParseData(std::string_view event, std::string_view data,
                               const ChatRequest& request) {
  (void)event;
  if (data.empty()) return;

  const std::optional<boost::json::value> j = json::TryParse(data);
  if (!j) {
    spdlog::warn("Skipping an unreadable line: {}", text::CollapseWhitespace(std::string(data.substr(0, 200))));
    return;
  }
  HandleJsonToken(*j, request);
}

void ChatCompletionsProvider::FinishStream(const ChatRequest& request) {
  FlushPendingToolCalls();

  if (!refusal_.empty()) {
    std::string refusal = std::move(refusal_);
    const bool has_content = std::any_of(
        acc_.output_blocks.begin(), acc_.output_blocks.end(),
        [](const OutputBlock& block) { return block.kind == OutputBlock::Kind::kText; });
    if (has_content && !request.on_output) refusal.insert(refusal.begin(), '\n');
    AppendContent(std::move(refusal), request);
  }
}

}  // namespace pu
