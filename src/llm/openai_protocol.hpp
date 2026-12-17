// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/http_client.hpp"
#include "pu/model/vendor.hpp"
#include "llm/request_style.hpp"
#include "pu/llm/streaming_provider.hpp"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <boost/json.hpp>

namespace pu::llm {

struct ResponseShape {
  std::string_view content_field = "content";
  std::string_view reasoning_field = "reasoning_content";
  std::string_view refusal_field = "refusal";

  std::string_view usage_field = "usage";
  std::string_view prompt_tokens_field = "prompt_tokens";
  std::string_view completion_tokens_field = "completion_tokens";
  std::string_view total_tokens_field = "total_tokens";

  std::string_view cached_tokens_parent = "prompt_tokens_details";
  std::string_view cached_tokens_nested_field = "cached_tokens";
  std::string_view cached_tokens_top_level_field = "prompt_cache_hit_tokens";

  std::string_view finish_reason_field = "finish_reason";
};

}  // namespace pu::llm

namespace pu {

class OpenAIProtocol : public StreamingProvider {
 public:
  struct Config {
    std::string address = "https://api.openai.com/v1";
    std::string endpoint_path = "/chat/completions";
    std::string model;
    float temperature = 0.7f;
    std::string api_key;
    std::optional<int> max_tokens;
    std::optional<float> top_p;
    std::optional<int> seed;
    std::vector<std::string> stop;
    std::optional<boost::json::value> response_schema;
    std::string thinking = "auto";
    llm::RequestStyle request_style;
    llm::ResponseShape shape;
    model::Billing billing;
    bool normalize_workbuddy_payload = false;
    std::vector<std::string> supported_efforts;
    void (*normalize_reasoning)(boost::json::value&, std::span<const std::string>) = nullptr;
    // The route's answer for one of the upstream's own business codes.
    llm::errc (*business_kind)(std::string_view code) = nullptr;
  };

  explicit OpenAIProtocol(const Config& config, std::shared_ptr<pu::http::HttpClient> http);

 protected:
  std::string LogTag() const override { return "OpenAI"; }

  std::string BuildRequest(const ChatRequest& request) const override;
  void ParseData(std::string_view event, std::string_view data,
                 const ChatRequest& request) override;
  void ResetTurnState() override;
  void FinishStream(const ChatRequest& request) override;

 private:
  void HandleJsonToken(const boost::json::value& j, const ChatRequest& request);
  void FlushPendingToolCalls();
  void StreamSentinel() override;
  std::size_t ToolSlot(const boost::json::value& call);
  int NextToolSortKey() const;

  Config config_;

  struct ToolCallAccumulator {
    int sort_key = 0;
    std::optional<int> index;
    std::string id, name, arguments;
  };
  std::vector<ToolCallAccumulator> pending_tools_;
  std::map<int, std::size_t> pending_tool_indexes_;
  std::unordered_map<std::string, std::size_t> pending_tool_ids_;
  bool saw_done_ = false;


  int reply_choice_index_ = -1;
  bool reported_extra_choice_ = false;

  std::string refusal_;

};

}  // namespace pu
