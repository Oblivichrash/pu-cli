// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/http_client.hpp"
#include "pu/core/retry.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/request_style.hpp"
#include "pu/llm/llm_provider.hpp"

namespace pu {

class StreamingProvider : public LLMProvider {
 public:
  ~StreamingProvider() override = default;

  ChatResult Chat(const ChatRequest& request) final;

 protected:
  StreamingProvider(std::string host, std::string endpoint_path, std::string api_key,
                    std::shared_ptr<pu::http::HttpClient> http,
                    llm::RequestStyle request_style = {});

  virtual std::string LogTag() const = 0;
  // One event's payload. The framing — which lines are data, where an event ends — belongs to
  // the format, and `core::SseParser` owns it; a provider reads payloads.
  //
  // `event` is the frame's own `event:` name, empty when it carried none. OpenAI and Ollama
  // name nothing and read only the payload; a protocol that dispatches on the event name —
  // Anthropic sends `message_start`, `content_block_delta` and the rest — reads it here rather
  // than sniffing the JSON for a `type` field that repeats what the frame already said.
  virtual void ParseData(std::string_view event, std::string_view data,
                         const ChatRequest& request) = 0;

  // Whether this gateway frames events or writes one JSON object per line. The parser is told,
  // so a stream that carries no `data:` prefix is still read as the format it is.
  virtual bool FramesBareLines() const { return false; }
  virtual std::string BuildRequest(const ChatRequest& request) const = 0;
  // A subclass's own per-turn state, which `Chat` cannot know about. The shared accumulators
  // are rebuilt by `Chat` itself, so they are not a subclass's to clear.
  virtual void ResetTurnState() {}
  virtual void FinishStream(const ChatRequest& request) { (void)request; }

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

  // How a turn is asked again when the gateway answers something transient. The default is
  // the policy a caller expects of a model endpoint; a caller with a reason to differ — a
  // test, a probe — sets its own before the turn.
  // Where an attachment's bytes are. A message names a buffer rather than carrying it, so the
  // one lookup a projection needs is given to the provider by whoever holds the store -- the
  // runtime -- and this layer still does not depend on `paging`.
  void SetPayloadLookup(llm::PayloadLookup lookup) { payload_lookup_ = std::move(lookup); }
  const llm::PayloadLookup& PayloadForTurn() const { return payload_lookup_; }

  void SetRetryPolicy(core::RetryPolicy policy) { retry_ = policy; }
  const core::RetryPolicy& RetryPolicyForTurn() const { return retry_; }



  void AppendContent(std::string_view text, const ChatRequest& request);
  void AppendReasoning(std::string_view text, const ChatRequest& request, std::string signature = {},
                       boost::json::value raw = nullptr);
  void AppendToolCall(ToolCall call, const ChatRequest& request);

  // Notes the keys on `j` that no entry of `read_keys` names. A gateway adding a field is
  // not an error, so nothing is thrown; the names are collected for a caller to look at
  // and a test to assert, which is what would have caught a count that was read nowhere.
  // A gateway names a field once per stream, so a stream's frames are not walked twice.
  void NoteUnreadFields(const boost::json::value& j, std::span<const std::string_view> read_keys);

  // Everything a turn accumulates, as one value. A turn begins by assigning a default one,
  // so a member added here is cleared by construction rather than by someone remembering to
  // add a line to a reset list.
  struct Accumulators {
    std::string content;
    std::vector<ReasoningBlock> reasoning;
    std::vector<ToolCall> tool_calls;
    std::string finish_reason;
    std::string response_model;
    std::optional<TokenUsage> usage;
    std::optional<std::string> response_id;
    boost::json::value raw_usage;
    std::vector<std::string> unread_fields;
    bool inspected_frame = false;

    // The turn as a caller sees it, moved out in one go. Written here rather than at the end
    // of `Chat` so the two lists of names — what a turn accumulates and what a result
    // carries — are one place, and a member added above is a member a compiler notices is
    // unaccounted for here.
    ChatResult IntoResult() &&;
  };

  Accumulators acc_;

 private:
  // One attempt: build, post, parse, finish. `Chat` calls this and decides whether to call it
  // again, so a retry rebuilds the turn from scratch rather than resuming half of one.
  void Attempt(const ChatRequest& request);

  std::string host_;
  std::string endpoint_path_;
  std::string api_key_;
  llm::RequestStyle request_style_;
  std::shared_ptr<pu::http::HttpClient> http_;
  core::RetryPolicy retry_;
};

}  // namespace pu
