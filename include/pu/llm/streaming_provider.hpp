// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/http_client.hpp"
#include "pu/core/retry.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/projection.hpp"
#include "llm/request_style.hpp"
#include "pu/llm/llm_provider.hpp"

namespace pu {

class StreamingProvider : public LLMProvider {
 public:
  ~StreamingProvider() override = default;

  ChatResult Chat(const ChatRequest& request) final;

  boost::asio::awaitable<ChatResult> ChatAsync(
      const ChatRequest& request, boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None()) override;

 protected:
  StreamingProvider(std::string address, std::string endpoint_path, std::string api_key,
                    std::shared_ptr<pu::http::HttpClient> http,
                    llm::RequestStyle request_style = {});

  virtual std::string LogTag() const = 0;
  virtual void ParseData(std::string_view event, std::string_view data,
                         const ChatRequest& request) = 0;

  virtual bool FramesBareLines() const { return false; }
  virtual std::string BuildRequest(const ChatRequest& request) const = 0;
  virtual void ResetTurnState() {}
  virtual void FinishStream(const ChatRequest& request) { (void)request; }
  virtual void StreamSentinel() {}

  // What a provider's own status means for this route. The status itself is not kept on the
  // failure -- an error is what a caller does next, not a number -- so the route that has a
  // hint to offer asks for the one status it speaks about.
  virtual std::string_view StatusHint(unsigned status) const {
    (void)status;
    return {};
  }

 protected:
  std::vector<std::string> StyleHeaders() const;

 private:
  llm::PayloadLookup payload_lookup_;

 public:
  virtual std::vector<std::string> Headers() const;

  void SetPayloadLookup(llm::PayloadLookup lookup) { payload_lookup_ = std::move(lookup); }
  const llm::PayloadLookup& PayloadForTurn() const { return payload_lookup_; }

  void SetConversationId(std::string conversation_id) {
    request_style_.conversation_id = std::move(conversation_id);
  }

  void SetRetryPolicy(core::RetryPolicy policy) { retry_ = policy; }
  const core::RetryPolicy& RetryPolicyForTurn() const { return retry_; }



  // `starts_block` marks a boundary the provider reported itself (for example
  // Anthropic's content_block_start), or a kind change the accumulator sees.
  // Deltas with no reported boundary continue the current text block.
  void AppendContent(std::string_view text, const ChatRequest& request,
                     bool starts_block = false);
  void AppendReasoning(std::string_view text, const ChatRequest& request,
                       bool starts_block = false, std::string signature = {});
  void MarkTextStart(const ChatRequest& request);
  void AppendToolCall(ToolCall call);

  // What the provider sent this turn that no parser read, by dotted path, the first value
  // winning. Containers ride capped; the whole record is capped per turn. It rides the
  // turn's own record, so a product's new field is data rather than a silence.
  void NoteUnread(std::string path, const boost::json::value& value);
  // Every key of `object` that is not in `read` is noted under `path.key`.
  void NoteUnreadKeys(const boost::json::value& object, std::string_view path,
                      std::initializer_list<std::string_view> read);
  void NoteUnreadKeys(const boost::json::value& object, std::string_view path,
                      std::span<const std::string_view> read);
  boost::json::value TakeUnread();

  // Set by a provider that reports a text block start before its first delta.
  // The next AppendContent opens a new stored block even when the first delta
  // arrives without its own boundary flag.
  bool text_start_pending_ = false;
  std::string text_start_pending_id_;

  struct Accumulators {
    std::vector<OutputBlock> output_blocks;
    std::string finish_reason;
    std::string response_model;
    std::optional<TokenUsage> usage;
    std::optional<std::string> response_id;

    ChatResult IntoResult() &&;
  };

  Accumulators acc_;
  bool delivered_this_attempt_ = false;
  bool delivered_this_turn_ = false;
  bool saw_data_event_ = false;

 private:
  boost::json::object unread_;
  std::size_t unread_bytes_ = 0;
  bool unread_truncated_ = false;

 private:
  void Attempt(const ChatRequest& request);

  std::string address_;
  std::string endpoint_path_;
  std::string api_key_;
  llm::RequestStyle request_style_;
  std::shared_ptr<pu::http::HttpClient> http_;
  core::RetryPolicy retry_;

  // The endpoint keys a model refused, and what the reader is told about it.
  std::vector<std::string> refused_keys_;
  std::string notice_;
};

}  // namespace pu
