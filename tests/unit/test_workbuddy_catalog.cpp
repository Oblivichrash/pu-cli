// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "tests/mocks/mock_http_client.hpp"
#include "products/workbuddy/catalog.hpp"
#include "products/support.hpp"

using namespace pu;
using namespace pu::tests;

TEST_CASE("[workbuddy] the catalogue is read on the chat base's origin, not under it",
          "[workbuddy]") {
  REQUIRE(products::WorkBuddyCatalogUrl("https://copilot.tencent.com/v2") ==
          "https://copilot.tencent.com/v3/config");
}

TEST_CASE("[workbuddy] a base carrying no version segment keeps its path",
          "[workbuddy]") {
  REQUIRE(products::WorkBuddyCatalogUrl("https://copilot.example.com") ==
          "https://copilot.example.com/v3/config");
}

TEST_CASE("[workbuddy] only the trailing v2 segment is replaced", "[workbuddy]") {
  REQUIRE(products::WorkBuddyCatalogUrl("https://proxy.example.com/copilot/v2") ==
          "https://proxy.example.com/copilot/v3/config");
}

namespace {

std::string WorkBuddyBody() {
  std::string body = "{\"code\":0,\"data\":{";
  body += "\"agents\":[{\"name\":\"cli\",\"models\":[\"glm-5.1\",\"glm-5.3\"]}],";
  body += "\"models\":[";
  body += "{\"id\":\"glm-5.1\",\"name\":\"GLM-5.1\",\"supportsToolCall\":true,";
  body += "\"supportsImages\":false,\"supportsReasoning\":true,\"onlyReasoning\":true,";
  body += "\"reasoning\":{\"effort\":\"medium\",\"defaultEffort\":\"high\",\"canDisableThinking\":true,\"supportedEfforts\":[\"off\",\"high\",\"max\"]},\"maxInputTokens\":200000},";
  body += "{\"id\":\"glm-5.3\",\"name\":\"GLM-5.3\",\"supportsToolCall\":true,";
  body += "\"supportsImages\":true,\"supportsReasoning\":true,\"onlyReasoning\":true,";
  body += "\"reasoning\":{\"effort\":\"high\"},\"maxInputTokens\":1000000}";
  body += "]}}";
  return body;
}

}  // namespace

TEST_CASE("[workbuddy] a catalogue entry carries what the address says about it",
          "[workbuddy]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, WorkBuddyBody()};
  };

  const std::unique_ptr<products::ModelLister> lister = products::MakeWorkBuddyLister({});
  const std::vector<products::ModelEntry> models =
      lister->ListModels("https://copilot.tencent.com/v2", "k", *mock);

  REQUIRE(models.size() == 2);
  REQUIRE(models[0].id == "glm-5.1");
  REQUIRE(models[0].caps.supports_tools == true);
  REQUIRE(models[0].caps.supports_images == false);
  REQUIRE(models[0].caps.reasoning);
  REQUIRE(models[0].caps.reasoning->requires_level);
  REQUIRE(models[0].caps.reasoning->levels ==
          std::vector<products::ReasoningEffort>{products::ReasoningEffort::kOff,
                                              products::ReasoningEffort::kHigh,
                                              products::ReasoningEffort::kMax});
  REQUIRE(models[0].caps.reasoning->default_level == products::ReasoningEffort::kHigh);
  REQUIRE(models[0].caps.reasoning->can_disable);
  REQUIRE(models[0].caps.modalities_input.empty());
  REQUIRE(models[0].caps.max_input_tokens == 200000);

  REQUIRE(models[1].id == "glm-5.3");
  REQUIRE(models[1].caps.supports_images == true);
  REQUIRE(models[1].caps.modalities_input == std::vector<std::string>{"text", "image"});
  REQUIRE(models[1].caps.reasoning);
  REQUIRE(models[1].caps.reasoning->levels.empty());
  REQUIRE(models[1].caps.max_input_tokens == 1000000);
}
