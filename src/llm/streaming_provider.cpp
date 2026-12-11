// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/error.hpp"
#include "pu/net/error.hpp"
#include <system_error>
#include "pu/llm/streaming_provider.hpp"


#include "pu/core/json.hpp"
#include "pu/core/sse_parser.hpp"
#include "pu/core/platform.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pu {

namespace {

// The endpoint keys a model may fix and refuse. A refusal that names one of
// them is answered by replaying the turn without it: the model fixes the key,
// and the endpoint cannot know that until the model says so.
constexpr std::string_view kSamplingKeys[] = {"temperature", "top_p", "max_tokens", "seed"};

std::string RefusedSamplingKey(std::string_view message, const std::string& body) {
  const std::optional<boost::json::value> parsed = json::TryParse(body);
  if (!parsed) return "";
  const boost::json::object* fields = parsed->if_object();
  if (fields == nullptr) return "";

  std::string named;
  for (const std::string_view key : kSamplingKeys) {
    if (!fields->contains(boost::json::string_view(key))) continue;
    if (message.find(key) == std::string_view::npos) continue;
    // Two keys named is a refusal the build does not read: it does not guess
    // which one the model wanted changed.
    if (!named.empty()) return "";
    named = std::string(key);
  }
  return named;
}

// The status a provider named in its own message. Only the hint below reads it, and only to
// tell a 404 from anything else.
unsigned StatusIn(std::string_view message) {
  const std::size_t at = message.find("HTTP error ");
  if (at == std::string_view::npos) return 0;
  const std::string_view digits = message.substr(at + 11, 3);
  if (digits.size() < 3) return 0;
  unsigned status = 0;
  for (const char c : digits) {
    if (c < '0' || c > '9') return 0;
    status = status * 10 + static_cast<unsigned>(c - '0');
  }
  return status;
}

std::string WithoutKeys(const std::string& body, const std::vector<std::string>& keys) {
  if (keys.empty()) return body;
  const std::optional<boost::json::value> parsed = json::TryParse(body);
  if (!parsed) return body;
  boost::json::value copy = *parsed;
  for (const std::string& key : keys) copy.as_object().erase(key);
  return boost::json::serialize(copy);
}

}  // namespace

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

void StreamingProvider::MarkTextStart(const ChatRequest& request) {
  text_start_pending_ = true;
  text_start_pending_id_ = uuid::Generate();
  if (request.on_output) {
    request.on_output(TextOutputEvent(std::string{}, true, text_start_pending_id_));
  }
}

void StreamingProvider::AppendContent(std::string_view text, const ChatRequest& request,
                                      bool starts_block) {
  if (text.empty()) return;

  const bool pending = text_start_pending_;
  const bool new_block = starts_block || pending || acc_.output_blocks.empty() ||
                         acc_.output_blocks.back().kind != OutputBlock::Kind::kText;
  std::string block_id;
  if (new_block) {
    block_id = pending ? std::move(text_start_pending_id_) : uuid::Generate();
    acc_.output_blocks.push_back(
        OutputBlock{block_id, OutputBlock::Kind::kText, std::string(text), {}, {}, {}});
  } else {
    acc_.output_blocks.back().text.append(text);
    block_id = acc_.output_blocks.back().id;
  }
  text_start_pending_ = false;
  text_start_pending_id_.clear();
  delivered_this_attempt_ = true;
  delivered_this_turn_ = true;
  if (request.on_output) {
    request.on_output(TextOutputEvent(std::string(text), new_block && !pending, block_id));
  }
}

void StreamingProvider::AppendReasoning(std::string_view text, const ChatRequest& request,
                                        bool starts_block, std::string signature) {
  if (text.empty()) return;

  // A provider may carry signature/raw metadata on a continuing delta. Those
  // describe the block, not a boundary; only the provider's explicit signal
  // opens a new one.
  const bool new_block = starts_block || acc_.output_blocks.empty();

  std::string block_id;
  if (acc_.output_blocks.empty() ||
      acc_.output_blocks.back().kind != OutputBlock::Kind::kReasoning || new_block) {
    block_id = uuid::Generate();
    acc_.output_blocks.push_back(OutputBlock{block_id, OutputBlock::Kind::kReasoning,
                                             std::string(text), std::move(signature), {}, {}});
  } else {
    acc_.output_blocks.back().text.append(text);
    if (!signature.empty()) acc_.output_blocks.back().signature = std::move(signature);
    block_id = acc_.output_blocks.back().id;
  }

  delivered_this_attempt_ = true;
  delivered_this_turn_ = true;
  if (request.on_output) {
    request.on_output(ReasoningOutputEvent(std::string(text), new_block, std::move(signature),
                                           block_id));
  }
}

void StreamingProvider::AppendToolCall(ToolCall call) {
  acc_.output_blocks.push_back(
      OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(call), {}});
  delivered_this_attempt_ = true;
  delivered_this_turn_ = true;
}

ChatResult StreamingProvider::Accumulators::IntoResult() && {
  ChatResult result;
  result.output_blocks = std::move(output_blocks);
  result.usage = usage;
  result.response_id = std::move(response_id);
  result.finish_reason = std::move(finish_reason);
  result.model = std::move(response_model);
  return result;
}

ChatResult StreamingProvider::Chat(const ChatRequest& request) {
  delivered_this_turn_ = false;
  try {
    core::WithRetry(
        retry_, nullptr, [this, &request] { Attempt(request); },
        [this] { return !delivered_this_turn_; });
  } catch (const std::system_error& e) {
    if (!request.previous_response_id || delivered_this_turn_) throw;
    spdlog::debug("{} refused the continuation ({}); replaying the local history", LogTag(),
                  e.what());
    ChatRequest whole = request;
    whole.previous_response_id.reset();
    core::WithRetry(retry_, nullptr, [this, &whole] { Attempt(whole); },
                    [this] { return !delivered_this_turn_; });
    acc_.response_id.reset();
  }
  ChatResult result = std::move(acc_).IntoResult();
  result.notice = notice_;
  return result;
}

void StreamingProvider::Attempt(const ChatRequest& request) {
  acc_ = Accumulators{};
  delivered_this_attempt_ = false;
  ResetTurnState();
  text_start_pending_ = false;
  text_start_pending_id_.clear();

  const std::string body = WithoutKeys(BuildRequest(request), refused_keys_);
  spdlog::debug("{} request: {} bytes", LogTag(), body.size());

  std::vector<std::string> headers = Headers();

  core::SseParser parser([&](const core::SseEvent& event) {
    if (event.data.empty() || event.data == "[DONE]") return;
    ParseData(event.event, event.data, request);
  });
  parser.SetBareLinesAreEvents(FramesBareLines());

  bool wrote = false;
  auto write_cb = [&](char* ptr, size_t total) -> size_t {
    wrote = true;
    delivered_this_attempt_ = true;
    delivered_this_turn_ = true;
    parser.Feed(ptr, total);
    if (request.cancel_token && request.cancel_token->load(std::memory_order_acquire)) return 0;
    return total;
  };

  const auto send = [&](const std::string& payload) {
    http_->PostStream(address_ + endpoint_path_, payload, headers, write_cb, request.cancel_token);
  };

  try {
    send(body);
  } catch (const std::system_error& e) {
    // A continuation the provider will not take is the caller's to replay, and `throw` keeps the
    // code the caller reads: rebuilding the failure from its own message used to drop it.
    if (request.previous_response_id) throw;
    // A turn that already began is not replayed: the model has said something.
    if (wrote) throw;

    const std::string key = RefusedSamplingKey(e.what(), body);
    if (key.empty()) {
      if (const std::string_view hint = StatusHint(StatusIn(e.what())); !hint.empty()) {
        throw std::system_error(e.code(), std::string(e.what()) + "; " + std::string(hint));
      }
      throw;
    }

    refused_keys_.push_back(key);
    notice_ = "The model refused " + key + "; the turn went without it. " + e.what();
    spdlog::warn("{} refused {}; the turn goes without it", LogTag(), key);
    acc_ = Accumulators{};
    ResetTurnState();
    text_start_pending_ = false;
    text_start_pending_id_.clear();
    send(WithoutKeys(body, refused_keys_));
  }

  parser.Finish();
  FinishStream(request);
}

}  // namespace pu
