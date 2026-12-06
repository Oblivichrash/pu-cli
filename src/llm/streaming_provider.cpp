// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/streaming_provider.hpp"

#include "pu/core/base.hpp"
#include "pu/core/sse_parser.hpp"
#include "pu/core/platform.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>

namespace pu {

StreamingProvider::StreamingProvider(std::string address, std::string endpoint_path,
                                     std::string api_key,
                                     std::shared_ptr<pu::http::HttpClient> http,
                                     llm::RequestStyle request_style)
    : address_(std::move(address)),
      endpoint_path_(std::move(endpoint_path)),
      api_key_(std::move(api_key)),
      request_style_(std::move(request_style)),
      http_(std::move(http)) {}

std::vector<std::string> StreamingProvider::StyleHeaders() const {
  return request_style_.Headers();
}

std::vector<std::string> StreamingProvider::Headers() const {
  std::vector<std::string> headers = {"Content-Type: application/json"};
  const std::string bearer = http::BearerHeader(api_key_);
  if (!bearer.empty()) headers.push_back(bearer);
  const std::vector<std::string> extra = StyleHeaders();
  headers.insert(headers.end(), extra.begin(), extra.end());
  return headers;
}

void StreamingProvider::AppendContent(std::string_view text, const ChatRequest& request) {
  if (text.empty()) return;
  acc_.content += text;
  if (request.on_content) request.on_content(text);
}

void StreamingProvider::AppendReasoning(std::string_view text, const ChatRequest& request,
                                        std::string signature, boost::json::value raw) {
  if (text.empty()) return;

  const bool starts_block = !signature.empty() || !raw.is_null();
  if (acc_.reasoning.empty() || starts_block) {
    ReasoningBlock block;
    block.signature = std::move(signature);
    if (!raw.is_null()) block.raw = std::move(raw);
    acc_.reasoning.push_back(std::move(block));
  }

  ReasoningBlock& block = acc_.reasoning.back();
  block.text.append(text);

  if (request.on_reasoning) request.on_reasoning(text);
}

void StreamingProvider::AppendToolCall(ToolCall call, const ChatRequest& request) {
  acc_.tool_calls.push_back(std::move(call));
  if (request.on_tool_call) request.on_tool_call(acc_.tool_calls.back());
}

void StreamingProvider::NoteUnreadFields(const boost::json::value& j,
                                         std::span<const std::string_view> read_keys) {
  if (acc_.inspected_frame) return;

  const boost::json::object* obj = j.if_object();
  if (obj == nullptr) return;
  acc_.inspected_frame = true;

  for (const auto& member : *obj) {
    const std::string_view key = member.key();
    const bool read = std::any_of(read_keys.begin(), read_keys.end(), [key](std::string_view name) {
      return name == key;
    });
    if (!read) acc_.unread_fields.emplace_back(key);
  }
}

ChatResult StreamingProvider::Accumulators::IntoResult() && {
  ChatResult result;
  result.content = std::move(content);
  result.tool_calls = std::move(tool_calls);
  result.reasoning = std::move(reasoning);
  result.usage = usage;
  result.response_id = std::move(response_id);
  result.raw_usage = std::move(raw_usage);
  result.unread_fields = std::move(unread_fields);
  result.finish_reason = std::move(finish_reason);
  result.model = std::move(response_model);
  return result;
}

ChatResult StreamingProvider::Chat(const ChatRequest& request) {
  try {
    core::WithRetry(retry_, nullptr, [this, &request] { Attempt(request); });
  } catch (const HttpError& e) {
    if (!request.previous_response_id) throw;
    spdlog::debug("{} refused the continuation ({}); replaying the local history", LogTag(),
                  e.what());
    ChatRequest whole = request;
    whole.previous_response_id.reset();
    core::WithRetry(retry_, nullptr, [this, &whole] { Attempt(whole); });
    acc_.response_id.reset();
  }
  return std::move(acc_).IntoResult();
}

void StreamingProvider::Attempt(const ChatRequest& request) {
  acc_ = Accumulators{};
  ResetTurnState();

  const std::string body = BuildRequest(request);
  spdlog::debug("{} request: {} bytes", LogTag(), body.size());

  std::vector<std::string> headers = Headers();

  core::SseParser parser([&](const core::SseEvent& event) {
    if (event.data.empty() || event.data == "[DONE]") return;
    ParseData(event.event, event.data, request);
  });
  parser.SetBareLinesAreEvents(FramesBareLines());

  auto write_cb = [&](char* ptr, size_t total) -> size_t {
    parser.Feed(ptr, total);
    if (request.cancel_token && request.cancel_token->load(std::memory_order_acquire)) return 0;
    return total;
  };

  try {
    http_->PostStream(address_ + endpoint_path_, body, headers, write_cb, request.cancel_token);
  } catch (const HttpError& e) {
    if (request.previous_response_id) throw HttpError(std::string(e.what()));
    if (const std::string_view hint = StatusHint(e.status()); !hint.empty()) {
      throw HttpError(std::string(e.what()) + "; " + std::string(hint), e.status());
    }
    throw;
  }

  parser.Finish();
  FinishStream(request);
}

}  // namespace pu
