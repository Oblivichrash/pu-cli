// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/error.hpp"
#include <system_error>
#include "pu/llm/responses_provider.hpp"


#include "pu/core/json.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/text.hpp"
#include "pu/llm/projection.hpp"

#include <spdlog/spdlog.h>

namespace pu {

namespace {

void AppendMessageItems(const ChatMessage& message, boost::json::array& items,
                        const llm::PayloadLookup& lookup) {
  if (message.role == kToolRole) {
    items.push_back(boost::json::value{
        {"type", "function_call_output"},
        {"call_id", message.tool_call_id},
        {"output", message.Text()},
    });
    return;
  }

  if (!message.Text().empty()) {
    items.push_back(boost::json::value{
        {"type", "message"},
        {"role", message.role},
        {"content", boost::json::array{boost::json::value{{"type", "input_text"},
                                                          {"text", message.Text()}}}},
    });
  }

  for (const ContentBlock& block : message.content) {
    if (block.kind != BlockKind::kImage) continue;
    std::string payload = block.HasPayload() ? block.data : std::string();
    if (payload.empty() && lookup) payload = lookup(block);
    if (payload.empty()) {
      throw std::system_error{llm::errc::not_supported, "the attachment '" +
                           (block.name.empty() ? block.media_type : block.name) +
                           "' is no longer in the store, so this turn cannot send it. Run the "
                           "command that read it again, or start a new conversation"};
    }
    items.push_back(boost::json::value{
        {"type", "message"},
        {"role", message.role},
        {"content", boost::json::array{boost::json::value{
                        {"type", "input_image"},
                        {"image_url", "data:" + block.media_type + ";base64," +
                                          text::EncodeBase64(payload)}}}},
    });
  }

  if (message.HasToolCalls()) {
    for (const boost::json::value& call : message.tool_calls.as_array()) {
      if (!json::HasKey(call, "function") || !call.at("function").is_object()) continue;
      const boost::json::value& function = call.at("function");
      const std::string arguments =
          json::ValueOrDefault<boost::json::value>(function, "arguments", boost::json::object{})
                  .is_string()
              ? boost::json::value_to<std::string>(
                    json::ValueOrDefault<boost::json::value>(function, "arguments", ""))
              : boost::json::serialize(
                    json::ValueOrDefault<boost::json::value>(function, "arguments", "{}"));
      items.push_back(boost::json::value{
          {"type", "function_call"},
          {"call_id", json::ValueOrDefault<std::string>(call, "id", "")},
          {"name", json::ValueOrDefault<std::string>(function, "name", "")},
          {"arguments", arguments},
      });
    }
  }
}

boost::json::value TextFormat(const boost::json::value& schema) {
  return boost::json::value{
      {"format",
       {{"type", "json_schema"}, {"name", "reply"}, {"schema", schema}, {"strict", true}}}};
}

}  // namespace

ResponsesProvider::ResponsesProvider(Config config, std::shared_ptr<pu::http::HttpClient> http)
    : StreamingProvider(config.address, config.endpoint_path, config.api_key, std::move(http), config.request_style),
      config_(std::move(config)) {}

std::string_view ResponsesProvider::StatusHint(unsigned status) const {
  if (status == 404) {
    return "the product may not route this model to its responses endpoint; switch the protocol "
           "or the model";
  }
  return {};
}

std::string ResponsesProvider::BuildRequest(const ChatRequest& request) const {
  const std::span<const ChatMessage> history = request.history;
  const std::span<const ToolDefinition> tools = request.tools;

  boost::json::value req = {{"model", config_.model}, {"stream", true}};
  if (request.previous_response_id) {
    req.as_object()["previous_response_id"] = *request.previous_response_id;
  }

  if (config_.max_tokens) req.as_object()["max_output_tokens"] = *config_.max_tokens;
  if (config_.top_p) req.as_object()["top_p"] = *config_.top_p;
  if (config_.thinking != "auto") {
    req.as_object()["reasoning"] = boost::json::value{{"effort", config_.thinking}};
  }

  std::string instructions;
  boost::json::array items;

  for (const ChatMessage& message : history) {
    if (message.role == kSystemRole) instructions = message.Text();
  }

  std::size_t first = 0;
  if (request.previous_response_id) {
    for (std::size_t i = history.size(); i > 0; --i) {
      if (history[i - 1].role == kAssistantRole) {
        first = i;
        break;
      }
    }
  }
  for (std::size_t i = first; i < history.size(); ++i) {
    const ChatMessage& message = history[i];
    if (message.role == kSystemRole) continue;
    AppendMessageItems(message, items, PayloadForTurn());
  }
  if (!instructions.empty()) req.as_object()["instructions"] = std::move(instructions);
  req.as_object()["input"] = std::move(items);

  if (config_.response_schema) {
    req.as_object()["text"] = TextFormat(*config_.response_schema);
  }

  if (!tools.empty()) {
    boost::json::array tools_json;
    for (const auto& tool : tools) {
      tools_json.push_back(boost::json::value{{"type", "function"},
                                              {"name", tool.name},
                                              {"description", tool.description},
                                              {"parameters", tool.Parameters()}});
    }
    req.as_object()["tools"] = std::move(tools_json);
  }

  return boost::json::serialize(req);
}

void ResponsesProvider::ResetTurnState() {
  open_ = OpenItem::kNone;
  open_call_ = OpenCall{};
  done_calls_.clear();
  reasoning_part_open_ = false;
}

void ResponsesProvider::ParseData(std::string_view event, std::string_view data,
                                  const ChatRequest& request) {
  (void)event;
  if (data.empty()) return;
  const std::optional<boost::json::value> j = json::TryParse(data);
  if (!j) {
    spdlog::warn("Skipping invalid JSON line from Responses");
    return;
  }
  HandleEvent(*j, request);
}

void ResponsesProvider::HandleEvent(const boost::json::value& j, const ChatRequest& request) {
  static constexpr std::string_view kReadKeys[] = {
      "type", "item", "item_id", "delta", "response", "output_index", "sequence_number",
  };
  NoteUnreadFields(j, kReadKeys);

  const std::string type = json::ValueOrDefault<std::string>(j, "type", "");
  if (type == "error" || type == "response.failed") {
    const boost::json::value& source =
        json::HasKey(j, "response") && j.at("response").is_object()
            ? json::ValueOrDefault<boost::json::value>(j.at("response"), "error", j)
            : j;
    const std::string detail = json::ErrorMessage(source);
    throw std::system_error{llm::errc::provider_refused, "provider error: " + (detail.empty() ? boost::json::serialize(j) : detail)};
  }

  if (type == "response.output_item.added") {
    HandleOutputItemAdded(j);
  } else if (type == "response.output_item.done") {
    HandleOutputItemDone(j, request);
  } else if (type == "response.output_text.delta") {
    HandleTextDelta(j, request);
  } else if (type.starts_with("response.reasoning")) {
    if (type == "response.reasoning_summary_text.delta") {
      const bool starts_block = !reasoning_part_open_;
      reasoning_part_open_ = true;
      AppendReasoning(json::ValueOrDefault<std::string>(j, "delta", ""), request, starts_block);
    } else if (type == "response.reasoning_summary_part.added" ||
               type == "response.reasoning_summary_part.done") {
      reasoning_part_open_ = false;
    }
  } else if (type == "response.completed") {
    HandleCompleted(j);
  }
}

void ResponsesProvider::HandleOutputItemAdded(const boost::json::value& j) {
  CloseOpenItem(ChatRequest{});
  if (!json::HasKey(j, "item") || !j.at("item").is_object()) return;
  const boost::json::value& item = j.at("item");
  if (json::ValueOrDefault<std::string>(item, "type", "") == "function_call") {
    open_ = OpenItem::kFunctionCall;
    open_call_ = OpenCall{};
    open_call_.id = json::ValueOrDefault<std::string>(item, "id", "");
    open_call_.call_id = json::ValueOrDefault<std::string>(item, "call_id", open_call_.id);
    open_call_.name = json::ValueOrDefault<std::string>(item, "name", "");
  } else {
    open_ = OpenItem::kOther;
  }
}

void ResponsesProvider::HandleOutputItemDone(const boost::json::value& j,
                                             const ChatRequest& request) {
  if (!json::HasKey(j, "item") || !j.at("item").is_object()) return;
  const boost::json::value& item = j.at("item");
  if (json::ValueOrDefault<std::string>(item, "type", "") != "function_call") {
    open_ = OpenItem::kNone;
    return;
  }

  ToolCall call;
  call.id = json::ValueOrDefault<std::string>(item, "call_id",
                                              json::ValueOrDefault<std::string>(item, "id", ""));
  call.name = json::ValueOrDefault<std::string>(item, "name", "");
  const std::string arguments = json::ValueOrDefault<std::string>(item, "arguments", "");
  if (!arguments.empty()) {
    if (std::optional<boost::json::value> parsed = json::TryParse(arguments)) {
      call.arguments = std::move(*parsed);
    } else {
      if (acc_.finish_reason == "max_output_tokens") {
        throw std::system_error{llm::errc::provider_refused, "tool call '" + call.name + "' was cut off by the output token cap"};
      }
      call.arguments = arguments;
    }
  }
  done_calls_.push_back(call.id);
  AppendToolCall(std::move(call), request);
  open_ = OpenItem::kNone;
}

void ResponsesProvider::HandleTextDelta(const boost::json::value& j,
                                        const ChatRequest& request) {
  AppendContent(json::ValueOrDefault<std::string>(j, "delta", ""), request);
}

void ResponsesProvider::HandleCompleted(const boost::json::value& j) {
  CloseOpenItem(ChatRequest{});
  if (!json::HasKey(j, "response") || !j.at("response").is_object()) return;
  const boost::json::value& response = j.at("response");

  acc_.response_model = json::ValueOrDefault<std::string>(response, "model", acc_.response_model);
  acc_.finish_reason =
      json::ValueOrDefault<std::string>(response, "status", acc_.finish_reason);
  if (json::HasKey(response, "id") && response.at("id").is_string()) {
    acc_.response_id = boost::json::value_to<std::string>(response.at("id"));
  }

  if (json::HasKey(response, "usage") && response.at("usage").is_object()) {
    const boost::json::value& usage = response.at("usage");
    TokenUsage counted = acc_.usage.value_or(TokenUsage{});
    if (json::HasKey(usage, "input_tokens")) {
      counted.prompt_tokens = json::ValueOrDefault<int>(usage, "input_tokens", 0);
    }
    if (json::HasKey(usage, "output_tokens")) {
      counted.completion_tokens = json::ValueOrDefault<int>(usage, "output_tokens", 0);
    }
    if (json::HasKey(usage, "total_tokens")) {
      counted.total_tokens = json::ValueOrDefault<int>(usage, "total_tokens", 0);
    }
    if (json::HasKey(usage, "input_tokens_details") &&
        usage.at("input_tokens_details").is_object()) {
      counted.cached_tokens = json::ValueOrDefault<int>(usage.at("input_tokens_details"),
                                                        "cached_tokens", 0);
    }
    acc_.usage = counted;
    acc_.raw_usage = usage;

    if (const model::Billing& billing = config_.billing;
        billing.kind == model::BillingKind::kReported && !billing.field.empty()) {
      if (json::HasKey(usage, billing.field) && usage.at(billing.field).is_number()) {
        counted.cost =
            Cost{usage.at(billing.field).to_number<double>(), std::string(billing.unit)};
        acc_.usage = counted;
      }
    }
  }
}

void ResponsesProvider::CloseOpenItem(const ChatRequest& request) {
  (void)request;
  open_call_ = OpenCall{};
  open_ = OpenItem::kNone;
}

void ResponsesProvider::FinishStream(const ChatRequest& request) {
  CloseOpenItem(request);

  const std::string open_id =
      open_call_.call_id.empty() ? open_call_.id : open_call_.call_id;
  if (open_ == OpenItem::kFunctionCall && !open_call_.name.empty() &&
      std::ranges::find(done_calls_, open_id) == done_calls_.end()) {
    ToolCall call;
    call.id = open_id;
    call.name = open_call_.name;
    AppendToolCall(std::move(call), request);
  }
  open_ = OpenItem::kNone;
  open_call_ = OpenCall{};
}

}  // namespace pu
