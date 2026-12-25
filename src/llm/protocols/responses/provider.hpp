// SPDX-License-Identifier: GPL-3.0-only
#pragma once



#include "pu/core/http_client.hpp"
#include "pu/llm/request_style.hpp"
#include "pu/products/route_adapter.hpp"
#include "llm/streaming_provider.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <boost/json.hpp>

namespace pu {

class ResponsesProvider : public StreamingProvider {
 public:
  struct Config {
    products::Protocol protocol = products::Protocol::kResponses;
    std::string address;
    std::string model;
    float temperature = 0.7f;
    std::string api_key;
    std::optional<int> max_tokens;
    std::optional<float> top_p;
    std::vector<std::string> stop;
    std::optional<boost::json::value> response_schema;
    products::NativeReasoning reasoning;
    llm::RequestStyle request_style;
    products::Billing billing;
    std::shared_ptr<products::RouteAdapter> route;
  };

  explicit ResponsesProvider(Config config, std::shared_ptr<pu::http::HttpClient> http);
  ~ResponsesProvider() override = default;

 protected:
  std::string LogTag() const override { return "Responses"; }

  std::string BuildRequest(const ChatRequest& request) const override;
  void ParseData(std::string_view event, std::string_view data,
                 const ChatRequest& request) override;
  void ResetTurnState() override;
  void FinishStream(const ChatRequest& request) override;
  std::string_view StatusHint(unsigned status) const override;
  bool RefusesContinuation(const http::StatusError& failure) const override;

 private:
  void HandleEvent(const boost::json::value& j, const ChatRequest& request);
  void HandleOutputItemAdded(const boost::json::value& j);
  void HandleOutputItemDone(const boost::json::value& j);
  void HandleTextDelta(const boost::json::value& j, const ChatRequest& request);
  void HandleCompleted(const boost::json::value& j);
  void CloseOpenItem(const ChatRequest& request);

  Config config_;

  enum class OpenItem { kNone, kFunctionCall, kOther };
  struct OpenCall {
    std::string id;
    std::string call_id;
    std::string name;
    std::string arguments;
  };

  OpenItem open_ = OpenItem::kNone;
  OpenCall open_call_;
  std::vector<std::string> done_calls_;
  bool reasoning_part_open_ = false;
};

}  // namespace pu
