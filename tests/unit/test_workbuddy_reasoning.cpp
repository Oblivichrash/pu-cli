// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>
#include <vector>

#include "pu/llm/llm_provider.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/model/model_binding.hpp"
#include "pu/model/reasoning.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "products/support.hpp"

using namespace pu;

namespace {

model::ReasoningSupport Support(std::vector<model::ReasoningEffort> levels,
                                bool can_disable = false) {
  model::ReasoningSupport support;
  support.levels = std::move(levels);
  support.can_disable = can_disable;
  return support;
}

model::NativeReasoning Resolve(model::ReasoningEffort requested,
                               std::optional<model::ReasoningSupport> support = std::nullopt) {
  model::ReasoningOptions options;
  options.effort = requested;
  return model::ResolveReasoning(products::WorkBuddyEffortDialect(), options, support);
}

}  // namespace

TEST_CASE("[workbuddy] a supported effort is sent unchanged", "[workbuddy]") {
  const auto resolved = Resolve(model::ReasoningEffort::kMedium,
                                Support({model::ReasoningEffort::kOff,
                                         model::ReasoningEffort::kLow,
                                         model::ReasoningEffort::kMedium,
                                         model::ReasoningEffort::kHigh},
                                        true));
  REQUIRE(resolved.native_word == "medium");
}

TEST_CASE("[workbuddy] an effort above the model range falls to its highest support",
          "[workbuddy]") {
  const auto resolved = Resolve(model::ReasoningEffort::kXHigh,
                                Support({model::ReasoningEffort::kLow,
                                         model::ReasoningEffort::kMedium,
                                         model::ReasoningEffort::kHigh}));
  REQUIRE(resolved.native_word == "high");
}

TEST_CASE("[workbuddy] off is refused when the model cannot disable reasoning",
          "[workbuddy]") {
  REQUIRE_THROWS_AS(
      Resolve(model::ReasoningEffort::kOff,
              Support({model::ReasoningEffort::kMedium, model::ReasoningEffort::kHigh})),
      std::invalid_argument);
}

TEST_CASE("[workbuddy] an unsupported effort between two levels takes the nearer one",
          "[workbuddy]") {
  const auto resolved = Resolve(model::ReasoningEffort::kMedium,
                                Support({model::ReasoningEffort::kLow,
                                         model::ReasoningEffort::kHigh}));
  REQUIRE(resolved.native_word == "low");
}

TEST_CASE("[workbuddy] max and ultra are not aliases", "[workbuddy]") {
  const auto support = Support({model::ReasoningEffort::kOff,
                                model::ReasoningEffort::kLow,
                                model::ReasoningEffort::kMedium,
                                model::ReasoningEffort::kHigh,
                                model::ReasoningEffort::kXHigh,
                                model::ReasoningEffort::kMax},
                               true);
  REQUIRE(Resolve(model::ReasoningEffort::kMax, support).native_word == "max");
  REQUIRE_THROWS_AS(Resolve(model::ReasoningEffort::kUltra, support), std::invalid_argument);
}

TEST_CASE("[workbuddy] an unknown model leaves its effort unchanged", "[workbuddy]") {
  REQUIRE(Resolve(model::ReasoningEffort::kMedium).native_word == "medium");
}

TEST_CASE("[workbuddy] the provider uses the cached model effort table", "[workbuddy]") {
  auto [http, mock] = tests::MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               pu::http::WriteCallback write_cb) {
    const std::string frame = "data: {\"choices\":[{\"delta\":{\"content\":\"p\"}}]}\n\n";
    write_cb(const_cast<char*>(frame.data()), frame.size());
  };

  model::ModelBinding cfg;
  cfg.product = model::ProductId::kWorkBuddy;
  cfg.protocol = model::Protocol::kChatCompletions;
  cfg.address = "https://copilot.tencent.com/v2";
  cfg.model = "deepseek-v4-pro";
  cfg.api_key = "key";
  cfg.reasoning.effort = model::ReasoningEffort::kXHigh;

  int catalogue_reads = 0;
  mock->simulate_get = [&catalogue_reads](const std::string&, const std::vector<std::string>&) {
    ++catalogue_reads;
    return pu::http::Response{
        200, R"({"data":{"models":[{"id":"deepseek-v4-pro","reasoning":{"supportedEfforts":["off","medium","high"]}}]}})"};
  };

  model::ModelProfile profile;
  for (const model::ModelEntry& entry : llm::ListModels(cfg, *http)) {
    if (entry.id == cfg.model) profile = model::ProfileOf(entry);
  }
  auto provider = llm::CreateProvider(cfg, http, profile);
  ChatMessage message;
  message.role = "user";
  message.SetText("Hi");
  const std::vector<ChatMessage> history{message};
  const std::vector<ToolDefinition> tools;
  provider->Chat(ChatRequest(history, tools));

  const boost::json::value body = boost::json::parse(mock->last_body);
  REQUIRE(body.at("reasoning_effort") == "high");
  REQUIRE(catalogue_reads == 1);

  auto second_provider = llm::CreateProvider(cfg, http, profile);
  REQUIRE(second_provider != nullptr);
  REQUIRE(catalogue_reads == 1);
}
