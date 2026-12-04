// SPDX-License-Identifier: GPL-3.0-only
#pragma once

//
// The OpenAI Responses wire format.
//
// It is not the same endpoint with a different path. A turn is a list of *items* rather than a
// list of messages, the reply is a sequence of typed events rather than a `choices` array, and
// the counts arrive on a terminal `response.completed` event rather than beside a `delta`. The
// four differences that are not renamings:
//
//   * `input` holds items (`{type:"message"}`, `{type:"function_call"}`, and a
//     `{type:"function_call_output"}` where the chat wire has a `tool` role), so the same stored
//     conversation is rebuilt rather than re-labelled;
//   * `instructions` is a top-level field and a system message is not accepted at all — the same
//     fold the Anthropic wire needs, for the same reason;
//   * `tools` are flat (`{type:"function", name, parameters}`) with no `function` wrapper, and a
//     call is answered by matching `call_id` rather than by carrying the call it answers;
//   * the reply is dispatched on `type` rather than on a delta position, and the words arrive as
//     `response.output_text.delta` rather than as `choices[0].delta.content`.
//
// The hosted tools this API offers (`web_search`, `file_search`, `code_interpreter`) are
// deliberately not requested: a tool in this tree is the agent's to run and to observe, and one
// the provider runs would move a step of the loop out of the loop. This provider speaks the wire
// for the models, not for the server-side tools.
//
// The in-memory conversation is a string plus a `tool_calls` array, so this provider is the one
// place the two representations meet, which is why it is a file of its own rather than the OpenAI
// parser with a name table.
//

#include "pu/core/http_client.hpp"
#include "pu/llm/request_style.hpp"
#include "pu/llm/streaming_provider.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <boost/json.hpp>

namespace pu {

class ResponsesProvider : public StreamingProvider {
 public:
  struct Config {
    std::string host = "https://api.openai.com/v1";
    std::string model;
    float temperature = 0.7f;
    std::string api_key;
    std::optional<int> max_tokens;
    std::optional<float> top_p;
    // The sequences that end a reply early. Filled by the same helper every other provider is
    // built through, which writes it whether or not a wire sends one.
    std::vector<std::string> stop;
    std::optional<boost::json::value> response_schema;
    ThinkingLevel thinking = ThinkingLevel::kServerDefault;
    llm::RequestStyle request_style;
    // How the product that built this provider prices a call. Default `kNone`: a provider built
    // without a gateway behind it — a test, a probe — must not invent a price.
    model::Billing billing;
  };

  explicit ResponsesProvider(Config config, std::shared_ptr<pu::http::HttpClient> http);
  ~ResponsesProvider() override = default;

 protected:
  std::string EndpointPath() const override { return "/responses"; }
  std::string LogTag() const override { return "Responses"; }

  std::string BuildRequest(std::span<const ChatMessage> history,
                           std::span<const ToolDefinition> tools) const override;
  void ParseData(std::string_view event, std::string_view data,
                 const ChatRequest& request) override;
  // Which output item is open, and the call it is building, are turn state rather than message
  // fields, so they are cleared with the rest of the turn.
  void ResetTurnState() override;
  void FinishStream(const ChatRequest& request) override;

 private:
  void HandleEvent(const boost::json::value& j, const ChatRequest& request);
  void HandleOutputItemAdded(const boost::json::value& j);
  void HandleOutputItemDone(const boost::json::value& j, const ChatRequest& request);
  void HandleTextDelta(const boost::json::value& j, const ChatRequest& request);
  void HandleCompleted(const boost::json::value& j);
  void CloseOpenItem(const ChatRequest& request);

  Config config_;

  // The item the stream is in the middle of. `response.output_item.done` closes it, and so does
  // a `response.completed` that arrives first.
  enum class OpenItem { kNone, kFunctionCall, kOther };
  struct OpenCall {
    std::string id;
    std::string call_id;
    std::string name;
    std::string arguments;
  };

  OpenItem open_ = OpenItem::kNone;
  OpenCall open_call_;
  // The item ids already answered. A call is reported both by `output_item.done` and by the
  // `response.completed` output list, and the same call taken twice is a tool run twice.
  std::vector<std::string> done_calls_;
};

}  // namespace pu
