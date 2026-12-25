// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/error.hpp"
#include "core/error.hpp"
#include "llm/upstream_failure.hpp"
#include "pu/core/retry.hpp"
#include <system_error>
#include "llm/streaming_provider.hpp"
#include "pu/core/status_error.hpp"

#include "pu/core/json.hpp"
#include "core/sse_parser.hpp"
#include "core/platform.hpp"
#include "core/text.hpp"

#include <spdlog/spdlog.h>

#include <boost/asio/steady_timer.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/use_future.hpp>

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
constexpr std::string_view kSamplingKeys[] = {"temperature", "top_p", "frequency_penalty",
                                              "presence_penalty", "max_tokens", "seed"};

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
                                     llm::RequestStyle request_style, llm::AuthSpec auth)
    : address_(std::move(address)),
      endpoint_path_(std::move(endpoint_path)),
      api_key_(std::move(api_key)),
      auth_(std::move(auth)),
      request_style_(std::move(request_style)),
      http_(std::move(http)) {}

std::vector<std::string> StreamingProvider::StyleHeaders() const {
  return request_style_.Headers();
}

std::vector<std::string> StreamingProvider::Headers() const {
  std::vector<std::string> headers = {"Content-Type: application/json"};
  const std::vector<std::string> auth_headers = llm::AuthHeaders(auth_, api_key_);
  headers.insert(headers.end(), auth_headers.begin(), auth_headers.end());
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
  result.remote_state_refused = remote_state_refused;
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
  boost::asio::io_context ioc;
  auto done = boost::asio::co_spawn(
      ioc,
      [&]() -> boost::asio::awaitable<ChatResult> {
        co_return co_await ChatAsync(request, ioc, request.cancel_token);
      },
      boost::asio::use_future);
  ioc.run();
  return done.get();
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

  const auto send = [&](const std::string& payload) -> boost::asio::awaitable<void> {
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

    co_await http_->StreamRequestAsync(http::HttpMethod::kPost, address_ + endpoint_path_,
                                       payload, headers,
                                       [&](char* ptr, size_t total) -> size_t {
                                         parser.Feed(ptr, total);
                                         if (cancel_token && cancel_token.IsCancelled()) {
                                           return 0;
                                         }
                                         return total;
                                       },
                                       ioc, cancel_token);
    parser.Finish();
  };

  bool refused_key = false;
  auto handle_refusal = [&](const std::system_error& e) -> bool {
    const std::string key = RefusedSamplingKey(e.what(), body);
    if (key.empty()) return false;

    refused_keys_.push_back(key);
    notice_ = "The model refused " + key + "; the turn went without it. " + e.what();
    spdlog::warn("{} refused {}; the turn goes without it", LogTag(), key);
    acc_ = Accumulators{};
    ResetTurnState();
    text_start_pending_ = false;
    text_start_pending_id_.clear();
    refused_key = true;
    return true;
  };

  try {
    co_await send(body);
  } catch (const http::StatusError& e) {
    if (delivered_this_attempt_ || saw_data_event_) throw;

    if (request.previous_response_id && RefusesContinuation(e)) {
      throw;
    }

    if (handle_refusal(e)) {
      // refused key handled; resend without it below
    } else {
      throw;
    }

  } catch (const std::system_error& e) {
    if (delivered_this_attempt_ || saw_data_event_) throw;
    if (request.previous_response_id) throw;

    const std::string key = RefusedSamplingKey(e.what(), body);
    if (key.empty()) throw;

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
    co_await send(WithoutKeys(body, refused_keys_));
  }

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
    } catch (const http::StatusError& e) {
      if (!request.previous_response_id || delivered_this_turn_ ||
          !RefusesContinuation(e)) {
        throw;
      }
      spdlog::debug("{} refused the continuation ({}); replaying the local history", LogTag(),
                    e.what());
      replay = true;
    }
    if (replay) {
      ChatRequest whole = request;
      whole.previous_response_id.reset();
      co_await RunWithRetryAsync(whole, ioc, cancel_token);
      acc_.response_id.reset();
      for (OutputBlock& block : acc_.output_blocks) block.response_id.reset();
      acc_.remote_state_refused = true;
    }
  }

  ChatResult result = std::move(acc_).IntoResult();
  result.notice = notice_;
  result.unread = TakeUnread();
  co_return result;
}

boost::asio::awaitable<void> StreamingProvider::RunWithRetryAsync(
    const ChatRequest& request, boost::asio::io_context& ioc,
    CancellationToken cancel_token) {
  const int attempts = std::max(1, retry_.max_attempts);
  for (int i = 0;; ++i) {
    std::optional<std::chrono::milliseconds> delay;
    auto should_retry = [&](const std::system_error& e,
                            const std::string& retry_after,
                            const std::string& body) -> bool {
      auto asked = core::AskedRetryDelay(retry_after);
      if (!asked.has_value() && !body.empty()) {
        asked = llm::ParseUpstreamFailure(body).retry_after;
      }
      if (asked.has_value()) {
        if (i + 1 >= attempts || delivered_this_turn_) return false;
        delay = asked;
        return true;
      }
      if (delivered_this_turn_) return false;
      const std::error_code& code = e.code();
      const bool retryable =
          core::IsTimeout(code) || code == std::errc::connection_refused ||
          code == std::errc::connection_reset || code == std::errc::connection_aborted ||
          code == std::errc::host_unreachable || code == std::errc::network_unreachable ||
          code == std::errc::broken_pipe || code == std::errc::not_connected ||
          code == llm::errc::provider_unavailable || code == llm::errc::rate_limited;
      if (!retryable) return false;
      const int allowed = core::IsTimeout(code)
                              ? std::min(attempts, std::max(1, retry_.max_timeout_attempts))
                              : attempts;
      if (i + 1 >= allowed) return false;
      delay = core::DelayBeforeNextAttempt(retry_, i);
      return true;
    };

    try {
      co_await AttemptAsync(request, ioc, cancel_token);
      co_return;
    } catch (const http::StatusError& e) {
      if (!should_retry(e, e.retry_after(), e.body())) throw;
    } catch (const std::system_error& e) {
      if (!should_retry(e, {}, {})) throw;
    }
    if (delay.has_value() && delay->count() > 0) {
      boost::asio::steady_timer timer(ioc);
      timer.expires_after(*delay);
      co_await timer.async_wait(boost::asio::use_awaitable);
    }
  }
}
}  // namespace pu
