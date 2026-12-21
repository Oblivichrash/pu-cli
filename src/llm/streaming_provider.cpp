// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/error.hpp"
#include "pu/core/error.hpp"
#include "pu/core/retry.hpp"
#include <system_error>
#include "pu/llm/streaming_provider.hpp"
#include "pu/core/status_error.hpp"


#include "pu/core/json.hpp"
#include "pu/core/sse_parser.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/status_error.hpp"
#include "pu/core/text.hpp"

#include <spdlog/spdlog.h>

#include <boost/asio/steady_timer.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <algorithm>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pu {

namespace {

bool ParseableJson(std::string_view data) {
  boost::system::error_code ec;
  boost::json::parse(data, ec);
  return !ec;
}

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

// A single unread value rides whole when it is small, and as a preview when it is not, so
// one verbose field cannot flood the record.
boost::json::value CappedUnreadValue(const boost::json::value& value) {
  const std::string text = boost::json::serialize(value);
  if (text.size() <= 512) return value;
  return boost::json::object{
      {"truncated", true},
      {"bytes", text.size()},
      {"preview", text::CollapseWhitespace(text.substr(0, 200))},
  };
}

void StreamingProvider::NoteUnread(std::string path, const boost::json::value& value) {
  if (unread_truncated_ || unread_.contains(path)) return;
  boost::json::value carried = CappedUnreadValue(value);
  const std::size_t cost = boost::json::serialize(carried).size() + path.size();
  if (unread_bytes_ + cost > 16 * 1024) {
    unread_truncated_ = true;
    unread_["_truncated"] = true;
    return;
  }
  unread_[path] = std::move(carried);
  unread_bytes_ += cost;
}

void StreamingProvider::NoteUnreadKeys(const boost::json::value& object, std::string_view path,
                                       std::initializer_list<std::string_view> read) {
  NoteUnreadKeys(object, path, std::span<const std::string_view>(read.begin(), read.size()));
}

void StreamingProvider::NoteUnreadKeys(const boost::json::value& object, std::string_view path,
                                       std::span<const std::string_view> read) {
  const boost::json::object* obj = object.if_object();
  if (obj == nullptr) return;
  for (const auto& member : *obj) {
    const bool known = std::any_of(read.begin(), read.end(),
                                   [&](std::string_view key) { return member.key() == key; });
    if (known) continue;
    std::string full(path);
    if (!full.empty()) full += '.';
    full += std::string(member.key());
    NoteUnread(std::move(full), member.value());
  }
}

boost::json::value StreamingProvider::TakeUnread() {
  if (unread_.empty()) return {};
  boost::json::value out = boost::json::object(unread_);
  unread_ = {};
  unread_bytes_ = 0;
  unread_truncated_ = false;
  return out;
}

ChatResult StreamingProvider::Chat(const ChatRequest& request) {
  delivered_this_turn_ = false;
  unread_ = {};
  unread_bytes_ = 0;
  unread_truncated_ = false;

  // Lambda to extract HTTP retry context from a caught system_error.
  // This replaces the generic BodyOf/RetryAfterOf/BusinessCodeOf helpers
  // with a single dynamic_cast at the call site.
  auto http_context = [this](const std::system_error& e) -> core::HttpRetryContext {
    const auto* carried = dynamic_cast<const http::StatusError*>(&e);
    if (!carried) return {};
    return {
      .retry_after = carried->retry_after(),
      .body = carried->body(),
      .business_code = carried->business_code(),
    };
  };

  try {
    core::WithRetry(retry_, nullptr,
                    [this, &request] { Attempt(request); },
                    [this] { return !delivered_this_turn_; },
                    http_context);
  } catch (const std::system_error& e) {
    if (!request.previous_response_id || delivered_this_turn_) throw;
    spdlog::debug("{} refused the continuation ({}); replaying the local history", LogTag(),
                  e.what());
    ChatRequest whole = request;
    whole.previous_response_id.reset();
    core::WithRetry(retry_, nullptr, [this, &whole] { Attempt(whole); },
                    [this] { return !delivered_this_turn_; },
                    http_context);
    acc_.response_id.reset();
  }

  ChatResult result = std::move(acc_).IntoResult();
  result.notice = notice_;
  result.unread = TakeUnread();
  return result;
}

void StreamingProvider::Attempt(const ChatRequest& request) {
  acc_ = Accumulators{};
  delivered_this_attempt_ = false;
  saw_data_event_ = false;
  ResetTurnState();
  text_start_pending_ = false;
  text_start_pending_id_.clear();

  const std::string body = WithoutKeys(BuildRequest(request), refused_keys_);
  spdlog::debug("{} request: {} bytes", LogTag(), body.size());

  std::vector<std::string> headers = Headers();

  core::SseParser parser([&](const core::SseEvent& event) {
    if (event.data.empty()) return;
    if (event.data == "[DONE]") {
      StreamSentinel();
      return;
    }
    if (!ParseableJson(event.data)) return;
    saw_data_event_ = true;
    ParseData(event.event, event.data, request);
  });
  parser.SetBareLinesAreEvents(FramesBareLines());

  bool wrote = false;
  auto write_cb = [&](char* ptr, size_t total) -> size_t {
    wrote = true;
    parser.Feed(ptr, total);
    if (request.cancel_token && request.cancel_token.IsCancelled()) return 0;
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
          if (const auto* carried = dynamic_cast<const http::StatusError*>(&e); carried) {
      if (const std::string_view hint = StatusHint(carried->status()); !hint.empty()) {
        throw std::system_error(e.code(), std::string(e.what()) + "; " + std::string(hint));
      }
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
  if (!saw_data_event_) {
    throw std::system_error{llm::errc::bad_response, "upstream stream contained no valid data events"};
  }
}


boost::asio::awaitable<void> StreamingProvider::AttemptAsync(
    const ChatRequest& request, boost::asio::io_context& ioc, CancellationToken cancel_token) {
  acc_ = Accumulators{};
  delivered_this_attempt_ = false;
  saw_data_event_ = false;
  ResetTurnState();
  text_start_pending_ = false;
  text_start_pending_id_.clear();

  std::string body = WithoutKeys(BuildRequest(request), refused_keys_);
  spdlog::debug("{} request: {} bytes", LogTag(), body.size());

  std::vector<std::string> headers = Headers();

  core::SseParser parser([&](const core::SseEvent& event) {
    if (event.data.empty()) return;
    if (event.data == "[DONE]") {
      StreamSentinel();
      return;
    }
    if (!ParseableJson(event.data)) return;
    saw_data_event_ = true;
    ParseData(event.event, event.data, request);
  });
  parser.SetBareLinesAreEvents(FramesBareLines());

  http::Response response;
  bool refused_key = false;
  try {
    response = co_await http_->StreamRequestAsync(http::HttpMethod::kPost,
                                                  address_ + endpoint_path_, body, headers,
                                                  ioc, cancel_token);
  } catch (const std::system_error& e) {
    if (delivered_this_attempt_ || saw_data_event_) throw;
    if (request.previous_response_id) throw;

    const std::string key = RefusedSamplingKey(e.what(), body);
    if (key.empty()) {
      if (const auto* carried = dynamic_cast<const http::StatusError*>(&e); carried) {
        if (const std::string_view hint = StatusHint(carried->status()); !hint.empty()) {
          throw std::system_error(e.code(), std::string(e.what()) + "; " + std::string(hint));
        }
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
    refused_key = true;
  }
  if (refused_key) {
    body = WithoutKeys(body, refused_keys_);
    response = co_await http_->StreamRequestAsync(http::HttpMethod::kPost,
                                                  address_ + endpoint_path_, body, headers,
                                                  ioc, cancel_token);
  }

  parser.Feed(response.body);
  parser.Finish();
  FinishStream(request);
  if (!saw_data_event_) {
    throw std::system_error{llm::errc::bad_response,
                            "upstream stream contained no valid data events"};
  }
}

boost::asio::awaitable<ChatResult> StreamingProvider::ChatAsync(
    const ChatRequest& request, boost::asio::io_context& ioc,
    CancellationToken cancel_token) {
  delivered_this_turn_ = false;
  unread_ = {};
  unread_bytes_ = 0;
  unread_truncated_ = false;

  // A coroutine cannot co_await from a catch block, so the failure is inspected after
  // the handler has been left.
  std::exception_ptr failure;
  try {
    co_await RunWithRetryAsync(request, ioc, cancel_token);
  } catch (...) {
    failure = std::current_exception();
  }

  if (failure) {
    bool replay = false;
    try {
      std::rethrow_exception(failure);
    } catch (const std::system_error& e) {
      if (!request.previous_response_id || delivered_this_turn_) throw;
      spdlog::debug("{} refused the continuation ({}); replaying the local history", LogTag(),
                    e.what());
      replay = true;
    }
    if (replay) {
      ChatRequest whole = request;
      whole.previous_response_id.reset();
      co_await RunWithRetryAsync(whole, ioc, cancel_token);
      acc_.response_id.reset();
    }
  }

  ChatResult result = std::move(acc_).IntoResult();
  result.notice = notice_;
  result.unread = TakeUnread();
  co_return result;
}

boost::asio::awaitable<void> StreamingProvider::RunWithRetryAsync(
    const ChatRequest& request, boost::asio::io_context& ioc, CancellationToken cancel_token) {
  auto http_context = [this](const std::system_error& e) -> core::HttpRetryContext {
    const auto* carried = dynamic_cast<const http::StatusError*>(&e);
    if (!carried) return {};
    return {
      .retry_after = carried->retry_after(),
      .body = carried->body(),
      .business_code = carried->business_code(),
    };
  };

  const int attempts = std::max(1, retry_.max_attempts);
  for (int i = 0;; ++i) {
    std::optional<std::chrono::milliseconds> delay;
    try {
      co_await AttemptAsync(request, ioc, cancel_token);
      co_return;
    } catch (const std::system_error& e) {
      const core::HttpRetryContext context = http_context(e);
      if (auto asked = core::RetryDelayFromContext(e, context); asked.has_value()) {
        if (i + 1 >= attempts || delivered_this_turn_) throw;
        delay = asked;
      } else {
        if (!core::IsRetryable(e.code()) || delivered_this_turn_) throw;
        const int allowed = (e.code() == core::errc::timed_out ||
                             e.code() == std::errc::timed_out)
                                ? std::min(attempts, std::max(1, retry_.max_timeout_attempts))
                                : attempts;
        if (i + 1 >= allowed) throw;
        delay = core::DelayBeforeNextAttempt(retry_, i);
      }
    }
    if (delay.has_value() && delay->count() > 0) {
      boost::asio::steady_timer timer(ioc);
      timer.expires_after(*delay);
      co_await timer.async_wait(boost::asio::use_awaitable);
    }
  }
}

}  // namespace pu
