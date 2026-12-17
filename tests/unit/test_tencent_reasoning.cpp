// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "pu/llm/llm_provider.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/model/model_binding.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "products/tencent/reasoning.hpp"

using namespace pu;

TEST_CASE("[tencent] a supported effort is sent unchanged", "[tencent]") {
  const std::vector<std::string> supported{"off", "low", "medium", "high"};

  REQUIRE(products::NormalizeTencentEffort("medium", supported) == "medium");
}

TEST_CASE("[tencent] an effort above the model range falls to its highest support",
          "[tencent]") {
  const std::vector<std::string> supported{"low", "medium", "high"};

  REQUIRE(products::NormalizeTencentEffort("xhigh", supported) == "high");
}

TEST_CASE("[tencent] an effort below the model range rises to its lowest support",
          "[tencent]") {
  const std::vector<std::string> supported{"medium", "high"};

  REQUIRE(products::NormalizeTencentEffort("off", supported) == "medium");
}

TEST_CASE("[tencent] an unsupported effort between two levels takes the nearer one",
          "[tencent]") {
  const std::vector<std::string> supported{"low", "high"};

  REQUIRE(products::NormalizeTencentEffort("medium", supported) == "low");
}

TEST_CASE("[tencent] none and ultra are not aliases", "[tencent]") {
  const std::vector<std::string> supported{"off", "low", "medium", "high", "xhigh", "max"};

  REQUIRE(products::NormalizeTencentEffort("none", supported) == "none");
  REQUIRE(products::NormalizeTencentEffort("ultra", supported) == "ultra");
}

TEST_CASE("[tencent] an unknown model leaves its effort unchanged", "[tencent]") {
  REQUIRE(products::NormalizeTencentEffort("medium", {}) == "medium");
}

TEST_CASE("[tencent] disabled DeepSeek thinking removes both effort fields", "[tencent]") {
  boost::json::value body = boost::json::parse(R"({
    "model": "deepseek-v4-pro",
    "reasoning_effort": "high",
    "reasoningEffort": "high",
    "extra_body": {"thinking": {"type": "disabled"}}
  })");

  const std::vector<std::string> supported{"off", "medium", "high"};
  products::NormalizeTencentReasoning(body, supported);

  REQUIRE_FALSE(body.as_object().contains("reasoning_effort"));
  REQUIRE_FALSE(body.as_object().contains("reasoningEffort"));
}

TEST_CASE("[tencent] the model effort table rewrites the request effort", "[tencent]") {
  boost::json::value body = boost::json::parse(R"({
    "model": "deepseek-v4-pro",
    "reasoning_effort": "xhigh"
  })");

  const std::vector<std::string> supported{"off", "medium", "high"};
  products::NormalizeTencentReasoning(body, supported);

  REQUIRE(body.at("reasoning_effort") == "high");
}

TEST_CASE("[tencent] the provider uses the cached model effort table", "[tencent]") {
  auto [http, mock] = tests::MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               pu::http::WriteCallback write_cb) {
    const std::string frame = "data: {\"choices\":[{\"delta\":{\"content\":\"p\"}}]}\n\n";
    write_cb(const_cast<char*>(frame.data()), frame.size());
  };

  model::ModelBinding cfg;
  cfg.product = model::ProductId::kTencent;
  cfg.protocol = model::Protocol::kChatCompletions;
  cfg.address = "https://copilot.tencent.com/v2";
  cfg.model = "deepseek-v4-pro";
  cfg.api_key = "key";
  cfg.route_values["thinking"] = "xhigh";

  int catalogue_reads = 0;
  mock->simulate_get = [&catalogue_reads](const std::string&, const std::vector<std::string>&) {
    ++catalogue_reads;
    return pu::http::Response{
        200, R"({"data":{"models":[{"id":"deepseek-v4-pro","reasoning":{"supportedEfforts":["off","medium","high"]}}]}})"};
  };

  auto provider = llm::CreateProvider(cfg, http);
  ChatMessage message;
  message.role = "user";
  message.SetText("Hi");
  const std::vector<ChatMessage> history{message};
  const std::vector<ToolDefinition> tools;
  provider->Chat(ChatRequest(history, tools));

  const boost::json::value body = boost::json::parse(mock->last_body);
  REQUIRE(body.at("reasoning_effort") == "high");
  REQUIRE(catalogue_reads == 1);

  auto second_provider = llm::CreateProvider(cfg, http);
  REQUIRE(second_provider != nullptr);
  REQUIRE(catalogue_reads == 1);
}
