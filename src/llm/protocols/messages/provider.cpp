// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/provider_error.hpp"
#include <system_error>
#include "llm/protocols/messages/provider.hpp"
#include "pu/llm/protocol_spec.hpp"


#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/core/platform.hpp"

#include <spdlog/spdlog.h>

#include <string>

namespace pu {
using namespace llm;

namespace {

boost::json::value ToolResultBlock(const ChatMessage& message) {
  boost::json::value block = {{"type", "tool_result"}, {"tool_use_id", message.tool_call_id}};
  if (!message.Text().empty()) block.as_object()["content"] = message.Text();
  return block;
}

boost::json::value ToolUseBlock(const ToolCall& call) {
  boost::json::value input = boost::json::object{};
  const boost::json::value& raw = call.arguments;
  if (raw.is_object() || raw.is_array()) {
    input = raw;
  } else if (raw.is_string()) {
    const std::string text = boost::json::value_to<std::string>(raw);
    if (std::optional<boost::json::value> parsed = json::TryParse(text)) {
      input = std::move(*parsed);
    } else if (!text.empty()) {
      input = text;
    }
  }
  return boost::json::value{{"type", "tool_use"}, {"id", call.id},
                            {"name", call.name}, {"input", input}};
}

std::string PayloadOf(const ContentBlock& block, const llm::PayloadLookup& lookup) {
  if (block.HasPayload()) return block.data;
  if (lookup) {
    std::string payload = lookup(block);
    if (!payload.empty()) return payload;
  }
  throw std::system_error{core::provider_errc::not_supported, "the attachment '" + (block.name.empty() ? block.media_type : block.name) +
                       "' is no longer in the store, so this turn cannot send it. Run the "
                       "command that read it again, or start a new conversation"};
}

boost::json::value ProjectMessage(const ChatMessage& message, const llm::PayloadLookup& lookup) {
  if (message.role == kToolRole) {
    boost::json::array blocks;
    blocks.push_back(ToolResultBlock(message));
    return boost::json::value{{"role", kUserRole}, {"content", std::move(blocks)}};
  }

  boost::json::array blocks;
  const auto attachment_source = [&](const ContentBlock& block) {
    return boost::json::object{{"type", "base64"},
                               {"media_type", block.media_type},
                               {"data", text::EncodeBase64(PayloadOf(block, lookup))}};
  };

  for (const ContentBlock& block : message.content) {
    if (block.kind == BlockKind::kText) {
      if (!block.text.empty()) blocks.push_back(boost::json::value{{"type", "text"}, {"text", block.text}});
      continue;
    }
    if (block.kind == BlockKind::kImage) {
      blocks.push_back(boost::json::value{
          {"type", "image"},
          {"source", attachment_source(block)},
      });
    } else {
      blocks.push_back(boost::json::value{
          {"type", "document"},
          {"source", attachment_source(block)},
          {"title", block.name},
      });
    }
  }
  for (const OutputBlock& block : message.output_blocks) {
    if (block.kind == OutputBlock::Kind::kReasoning) {
      if (block.text.empty()) continue;
      blocks.push_back(boost::json::value{
          {"type", "thinking"}, {"thinking", block.text}, {"signature", block.signature}});
    } else if (block.kind == OutputBlock::Kind::kText) {
      if (block.text.empty()) continue;
      blocks.push_back(boost::json::value{{"type", "text"}, {"text", block.text}});
    } else {
      blocks.push_back(ToolUseBlock(block.tool));
    }
  }

  if (blocks.empty()) blocks.push_back(boost::json::value{{"type", "text"}, {"text", ""}});
  return boost::json::value{{"role", message.role}, {"content", std::move(blocks)}};
}

}  // namespace

MessagesProvider::MessagesProvider(Config config, std::shared_ptr<pu::http::HttpClient> http)
    : StreamingProvider(config.address, std::string(llm::ProtocolSpecFor(config.protocol).endpoint_path), config.api_key, std::move(http), config.request_style, config.auth),
      config_(std::move(config)) {}

std::string MessagesProvider::BuildRequest(const ChatRequest& request) const {
  const std::span<const ChatMessage> history = request.history;
  const std::span<const ToolDefinition> tools = request.tools;

  boost::json::value req = {
      {"model", config_.model},
      {"stream", true},
  };
  if (config_.max_tokens) req.as_object()["max_tokens"] = *config_.max_tokens;
  if (config_.temperature) req.as_object()["temperature"] = *config_.temperature;

  if (config_.top_p) req.as_object()["top_p"] = *config_.top_p;
  if (!config_.stop.empty()) req.as_object()["stop_sequences"] = boost::json::value_from(config_.stop);

  const auto& reasoning_wire =
      ProtocolSpecFor(config_.protocol).reasoning_wire;
  if (config_.reasoning.kind == products::NativeReasoning::Kind::kBudget) {
    if (!reasoning_wire.supports_budget) {
      throw std::system_error{core::provider_errc::not_supported,
                              "this protocol does not carry a reasoning budget"};
    }
    req.as_object()["thinking"] = boost::json::value{
        {"type", "enabled"}, {"budget_tokens", config_.reasoning.budget_tokens}};
    req.as_object().erase("temperature");
  } else if (config_.reasoning.kind == products::NativeReasoning::Kind::kEffort) {
    if (reasoning_wire.effort_field.empty()) {
      throw std::system_error{core::provider_errc::not_supported,
                              "this protocol does not carry a reasoning effort"};
    }
  }

  std::string system_text;
  boost::json::array messages;
  for (const ChatMessage& message : history) {
    if (message.role == kSystemRole) {
      system_text = message.Text();
      continue;
    }
    messages.push_back(ProjectMessage(message, PayloadForTurn()));
  }
  if (!system_text.empty()) req.as_object()["system"] = std::move(system_text);
  req.as_object()["messages"] = std::move(messages);

  const auto& wire_caps = ProtocolSpecFor(config_.protocol).capabilities;
  if (!tools.empty()) {
    boost::json::array tools_json;
    for (const auto& tool : tools) {
      boost::json::value entry;
      if (wire_caps.tool_schema_format ==
          ProtocolCapabilities::ToolSchemaFormat::kInputSchema) {
        entry = boost::json::value{
            {"name", tool.name}, {"description", tool.description},
            {"input_schema", tool.Parameters()}};
      } else if (wire_caps.tool_schema_format ==
                 ProtocolCapabilities::ToolSchemaFormat::kFlat) {
        entry = boost::json::value{{"type", "function"}, {"name", tool.name},
                                   {"description", tool.description},
                                   {"parameters", tool.Parameters()}};
      } else {
        boost::json::value function_obj = {{"name", tool.name},
                                           {"description", tool.description},
                                           {"parameters", tool.Parameters()}};
        entry = boost::json::value{{"type", "function"}, {"function", function_obj}};
      }
      tools_json.push_back(std::move(entry));
    }
    req.as_object()["tools"] = std::move(tools_json);
  }

  return boost::json::serialize(req);
}

void MessagesProvider::ResetTurnState() {
  open_ = OpenBlock::kNone;
  open_tool_ = OpenToolUse{};
  pending_signature_.clear();
  thinking_started_ = false;
}

void MessagesProvider::ParseData(std::string_view event, std::string_view data,
                                  const ChatRequest& request) {
  if (data.empty()) return;
  const std::optional<boost::json::value> j = json::TryParse(data);
  if (!j) {
    spdlog::warn("Skipping an unreadable Anthropic line: {}",
                 text::CollapseWhitespace(std::string(data.substr(0, 200))));
    return;
  }
  HandleEvent(event, *j, request);
}

void MessagesProvider::HandleEvent(std::string_view event, const boost::json::value& j,
                                    const ChatRequest& request) {
  if (event == "error" || (json::HasKey(j, "type") &&
                           json::ValueOrDefault<std::string>(j, "type", "") == "error")) {
    const std::string detail = json::HasKey(j, "error") ? json::ErrorMessage(j.at("error"))
                                                        : json::ErrorMessage(j);
    throw std::system_error{core::provider_errc::provider_refused, "provider error: " + (detail.empty() ? boost::json::serialize(j) : detail)};
  }

  if (event == "content_block_start") {
    HandleContentBlockStart(j, request);
  } else if (event == "content_block_delta") {
    HandleContentBlockDelta(j, request);
  } else if (event == "content_block_stop") {
    CloseOpenBlock();
  } else if (event == "message_delta") {
    HandleMessageDelta(j);
  } else if (event == "message_start") {
    if (json::HasKey(j, "message") && j.at("message").is_object()) {
      const boost::json::value& message = j.at("message");
      acc_.response_model = json::ValueOrDefault<std::string>(message, "model", "");
      if (json::HasKey(message, "usage") && message.at("usage").is_object()) {
        TokenUsage counted = acc_.usage.value_or(TokenUsage{});
        counted.prompt_tokens = json::ValueOrDefault<int>(message.at("usage"), "input_tokens", 0);
        NoteUnreadKeys(message.at("usage"), "message.usage",
                       {"input_tokens", config_.billing.field});
        ReadReportedCost(message.at("usage"), config_.billing, counted);
        acc_.usage = counted;
      }
      NoteUnreadKeys(message, "message", {"model", "usage"});
    }
  } else if (event == "message_stop") {
    CloseOpenBlock();
  } else if (event != "ping") {
    NoteUnread("event", boost::json::value(std::string(event)));
  }
}

void MessagesProvider::HandleContentBlockStart(const boost::json::value& j,
                                                const ChatRequest& request) {
  CloseOpenBlock();

  if (!json::HasKey(j, "content_block") || !j.at("content_block").is_object()) return;
  const boost::json::value& block = j.at("content_block");
  const std::string type = json::ValueOrDefault<std::string>(block, "type", "");

  if (type == "tool_use") {
    open_ = OpenBlock::kToolUse;
    open_tool_ = OpenToolUse{};
    open_tool_.id = json::ValueOrDefault<std::string>(block, "id", "");
    open_tool_.name = json::ValueOrDefault<std::string>(block, "name", "");
    if (json::HasKey(block, "input") && block.at("input").is_object()) {
      const boost::json::object& input = block.at("input").as_object();
      if (!input.empty()) open_tool_.arguments = boost::json::serialize(input);
    }
  } else if (type == "thinking") {
    open_ = OpenBlock::kThinking;
    pending_signature_.clear();
    thinking_started_ = false;
  } else if (type == "text") {
    open_ = OpenBlock::kText;
    const std::string first = json::ValueOrDefault<std::string>(block, "text", "");
    if (!first.empty()) {
      AppendContent(first, request, /*starts_block=*/true);
    } else {
      MarkTextStart(request);
    }
  } else {
    // A block kind this build does not model rides the turn's record whole, so a product's
    // new block is data rather than a silence.
    NoteUnread("content_block.type", boost::json::value(type));
    NoteUnread("content_block", block);
    open_ = OpenBlock::kOther;
  }
}

void MessagesProvider::HandleContentBlockDelta(const boost::json::value& j,
                                                const ChatRequest& request) {
  if (!json::HasKey(j, "delta") || !j.at("delta").is_object()) return;
  const boost::json::value& delta = j.at("delta");
  const std::string type = json::ValueOrDefault<std::string>(delta, "type", "");

  if (type == "text_delta") {
    AppendContent(json::ValueOrDefault<std::string>(delta, "text", ""), request);
  } else if (type == "thinking_delta") {
    const bool starts_block = open_ == OpenBlock::kThinking && !thinking_started_;
    thinking_started_ = true;
    AppendReasoning(json::ValueOrDefault<std::string>(delta, "thinking", ""), request,
                    starts_block);
  } else if (type == "signature_delta") {
    pending_signature_ += json::ValueOrDefault<std::string>(delta, "signature", "");
  } else if (type == "input_json_delta") {
    open_tool_.arguments += json::ValueOrDefault<std::string>(delta, "partial_json", "");
  } else {
    NoteUnread("delta.type", boost::json::value(type));
    NoteUnread("delta", delta);
  }
}

void MessagesProvider::HandleMessageDelta(const boost::json::value& j) {
  if (json::HasKey(j, "delta") && j.at("delta").is_object()) {
    const boost::json::value& delta = j.at("delta");
    acc_.finish_reason =
        json::ValueOrDefault<std::string>(delta, "stop_reason", acc_.finish_reason);
    static constexpr std::string_view kKnown[] = {"end_turn", "max_tokens", "stop_sequence",
                                                  "tool_use"};
    if (!acc_.finish_reason.empty() &&
        std::none_of(std::begin(kKnown), std::end(kKnown),
                     [&](std::string_view known) { return acc_.finish_reason == known; })) {
      NoteUnread("delta.stop_reason", delta.at("stop_reason"));
    }
    NoteUnreadKeys(delta, "delta", {"stop_reason"});
  }
  if (json::HasKey(j, "usage") && j.at("usage").is_object()) {
    const boost::json::value& usage = j.at("usage");
    TokenUsage counted = acc_.usage.value_or(TokenUsage{});
    if (json::HasKey(usage, "output_tokens")) {
      counted.completion_tokens = json::ValueOrDefault<int>(usage, "output_tokens", 0);
    }
    if (json::HasKey(usage, "input_tokens")) {
      counted.prompt_tokens = json::ValueOrDefault<int>(usage, "input_tokens", 0);
    }
    if (json::HasKey(usage, "cache_read_input_tokens")) {
      counted.cached_tokens = json::ValueOrDefault<int>(usage, "cache_read_input_tokens", 0);
    }
    NoteUnreadKeys(usage, "usage",
                   {"output_tokens", "input_tokens", "cache_read_input_tokens",
                    config_.billing.field});
    ReadReportedCost(usage, config_.billing, counted);
    acc_.usage = counted;
  }
}

void MessagesProvider::CloseOpenBlock() {
  if (open_ == OpenBlock::kToolUse) {
    ToolCall call;
    call.id = open_tool_.id;
    call.name = open_tool_.name;
    if (!open_tool_.arguments.empty()) {
      if (std::optional<boost::json::value> parsed = json::TryParse(open_tool_.arguments)) {
        call.arguments = std::move(*parsed);
      } else {
        if (acc_.finish_reason == "max_tokens") {
          throw std::system_error{core::provider_errc::incomplete_tool_call, "tool call '" + call.name + "' was cut off by the output token cap"};
        }
        call.arguments = open_tool_.arguments;
      }
    }
    AppendToolCall(std::move(call));
    open_tool_ = OpenToolUse{};
  } else if (open_ == OpenBlock::kThinking) {
    // The signature belongs to the block that just closed, not to whichever
    // block happens to be last when the stream ends.
    for (auto it = acc_.output_blocks.rbegin(); it != acc_.output_blocks.rend(); ++it) {
      if (it->kind != OutputBlock::Kind::kReasoning) break;
      if (!pending_signature_.empty()) it->signature = pending_signature_;
      break;
    }
    pending_signature_.clear();
  }
  open_ = OpenBlock::kNone;
}

void MessagesProvider::FinishStream(const ChatRequest& request) {
  (void)request;
  CloseOpenBlock();
}

}  // namespace pu
