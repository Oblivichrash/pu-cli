// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include "pu/core/auth.hpp"
#include "pu/core/http_client.hpp"
#include "pu/products/route_adapter.hpp"
#include "llm/streaming_provider.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <boost/json.hpp>

namespace pu {

class MessagesProvider : public StreamingProvider {
 public:
  struct Config {
    products::Protocol protocol = products::Protocol::kMessages;
    std::string address;
    std::string model;
    std::optional<float> temperature;
    std::string api_key;
    core::AuthSpec auth;
    core::RequestStyle request_style;
    std::optional<int> max_tokens;
    std::optional<float> top_p;
    std::vector<std::string> stop;
    products::NativeReasoning reasoning;
    products::Billing billing;
  };

  explicit MessagesProvider(Config config, std::shared_ptr<pu::http::HttpClient> http);
  ~MessagesProvider() override = default;

 protected:
  std::string LogTag() const override { return "Anthropic"; }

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
  void CloseOpenBlock();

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
