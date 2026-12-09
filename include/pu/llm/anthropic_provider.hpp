// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include "pu/core/http_client.hpp"
#include "pu/llm/request_style.hpp"
#include "pu/llm/streaming_provider.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <boost/json.hpp>

namespace pu {

class AnthropicProvider : public StreamingProvider {
 public:
  static constexpr const char* kApiVersion = "2023-06-01";

  struct Config {
    std::string address = "https://api.anthropic.com/v1";
    std::string endpoint_path = "/messages";
    std::string model;
    float temperature = 0.7f;
    std::string api_key;
    llm::RequestStyle request_style;
    int max_tokens = 8192;
    std::optional<float> top_p;
    std::vector<std::string> stop;
    std::string thinking = "auto";
    std::optional<int> thinking_budget;
  };

  explicit AnthropicProvider(Config config, std::shared_ptr<pu::http::HttpClient> http);
  ~AnthropicProvider() override = default;

 protected:
  std::string LogTag() const override { return "Anthropic"; }

  std::vector<std::string> Headers() const override;
  std::string BuildRequest(const ChatRequest& request) const override;
  void ParseData(std::string_view event, std::string_view data,
                 const ChatRequest& request) override;
  void ResetTurnState() override;
  void FinishStream(const ChatRequest& request) override;

 private:
  void HandleEvent(std::string_view event, const boost::json::value& j,
                   const ChatRequest& request);
  void HandleContentBlockStart(const boost::json::value& j, const ChatRequest& request);
  void HandleContentBlockDelta(const boost::json::value& j, const ChatRequest& request);
  void HandleMessageDelta(const boost::json::value& j);
  void CloseOpenBlock(const ChatRequest& request);

  Config config_;

  enum class OpenBlock { kNone, kText, kThinking, kToolUse, kOther };
  struct OpenToolUse {
    std::string id;
    std::string name;
    std::string arguments;
  };

  OpenBlock open_ = OpenBlock::kNone;
  OpenToolUse open_tool_;
  std::string pending_signature_;
  bool thinking_started_ = false;
};

}  // namespace pu
