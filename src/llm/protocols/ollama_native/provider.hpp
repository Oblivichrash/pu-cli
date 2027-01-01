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

class OllamaNativeProvider : public StreamingProvider {
 public:
  struct Config {
    products::Protocol protocol = products::Protocol::kOllamaNative;
    std::string address;
    std::string model;
    std::optional<float> temperature;
    std::string api_key;
    core::AuthSpec auth;
    core::RequestStyle request_style;
    std::string keep_alive = "30m";  // keep the model loaded so the prompt KV cache persists
    products::NativeReasoning reasoning;
    products::ReasoningEchoSpec reasoning_echo;
    std::optional<float> top_p;
    std::optional<int> seed;
    std::vector<std::string> stop;
  };

  explicit OllamaNativeProvider(Config config, std::shared_ptr<pu::http::HttpClient> http);
  ~OllamaNativeProvider() override = default;

 protected:
  std::string LogTag() const override { return "Ollama"; }

  std::string BuildRequest(const ChatRequest& request) const override;
  void ParseData(std::string_view event, std::string_view data,
                 const ChatRequest& request) override;
  bool FramesBareLines() const override { return true; }

 private:
  void HandleJsonToken(const boost::json::value& j, const ChatRequest& request);

  Config config_;
};

}  // namespace pu
