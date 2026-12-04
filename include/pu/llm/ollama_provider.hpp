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

class OllamaProvider : public StreamingProvider {
 public:
  struct Config {
    std::string host = "http://localhost:11434";
    std::string model;
    float temperature = 0.7f;
    std::string api_key;
    llm::RequestStyle request_style;
    std::string keep_alive = "30m";  // keep the model loaded so the prompt KV cache persists
    ThinkingLevel thinking = ThinkingLevel::kServerDefault;
    // Sent only when set: an absent value leaves the product's own default in place.
    std::optional<float> top_p;
    std::optional<int> seed;
    // The sequences that end a reply early, sent as `stop`. Empty sends none.
    std::vector<std::string> stop;
  };

  explicit OllamaProvider(Config config, std::shared_ptr<pu::http::HttpClient> http);
  ~OllamaProvider() override = default;

 protected:
  std::string EndpointPath() const override { return "/api/chat"; }
  std::string LogTag() const override { return "Ollama"; }

  std::string BuildRequest(std::span<const ChatMessage> history,
                           std::span<const ToolDefinition> tools) const override;
  void ParseData(std::string_view event, std::string_view data,
                 const ChatRequest& request) override;
  // Ollama writes newline-delimited JSON: one object per line, and no event framing at all.
  bool FramesBareLines() const override { return true; }

 private:
  void HandleJsonToken(const boost::json::value& j, const ChatRequest& request);

  Config config_;
};

}  // namespace pu
