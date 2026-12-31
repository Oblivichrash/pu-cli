// SPDX-License-Identifier: GPL-3.0-only
#include <functional>
#include "pu/core/provider_error.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <string>
#include <vector>

#include "llm/model_check.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/products/model_binding.hpp"

#include "tests/mocks/mock_http_client.hpp"
#include "tests/mocks/test_helpers.hpp"

using namespace pu;
using namespace pu::tests;

namespace {

void AnswerWithContent(MockHttpClient& mock, const std::string& content) {
  mock.simulate_response = [content](const std::string&, const std::string&,
                                     const std::vector<std::string>&,
                                     std::function<size_t(char*, size_t)> write_cb) {
    const std::string frame =
        "data: {\"choices\":[{\"delta\":{\"content\":\"" + content + "\"}}]}\n\n" +
        std::string("data: [DONE]\n\n");
    write_cb(const_cast<char*>(frame.data()), frame.size());
  };
}

std::vector<products::ModelEntry> EntriesOf(std::initializer_list<const char*> ids) {
  std::vector<products::ModelEntry> entries;
  for (const char* id : ids) entries.push_back(products::ModelEntry{id, {}});
  return entries;
}

}  // namespace

TEST_CASE("[model_check] a model that answers is reported as answered",
          "[model_check]") {
  auto [http, mock] = MakeMockHttpClient();
  AnswerWithContent(*mock, "p");

  const auto checks = llm::VerifyModels(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"),
      EntriesOf({"m-one", "m-two"}), http);

  REQUIRE(checks.size() == 2);
  REQUIRE(checks[0].model == "m-one");
  REQUIRE(checks[0].answered);
  REQUIRE(checks[0].detail.empty());
  REQUIRE(checks[1].model == "m-two");
  REQUIRE(checks[1].answered);
}

TEST_CASE("[model_check] the probe names the model under test, not the active one",
          "[model_check]") {
  auto [http, mock] = MakeMockHttpClient();
  AnswerWithContent(*mock, "p");

  (void)llm::VerifyModels(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), EntriesOf({"org/two"}),
      http);

  REQUIRE(mock->last_body.find("\"model\":\"org/two\"") != std::string::npos);
}

TEST_CASE("[model_check] a refusal is a result, not a throw, and the loop goes on",
          "[model_check]") {
  auto [http, mock] = MakeMockHttpClient();
  int calls = 0;
  mock->simulate_response = [&calls](const std::string&, const std::string&,
                                     const std::vector<std::string>&,
                                     std::function<size_t(char*, size_t)> write_cb) {
    ++calls;
    if (calls == 1) throw std::system_error{pu::core::provider_errc::provider_refused, "HTTP error 400: Model unavailable"};
    const std::string frame = "data: {\"choices\":[{\"delta\":{\"content\":\"p\"}}]}\n\n";
    write_cb(const_cast<char*>(frame.data()), frame.size());
  };

  const auto checks = llm::VerifyModels(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"),
      EntriesOf({"dead", "live"}), http);

  REQUIRE(checks.size() == 2);
  REQUIRE_FALSE(checks[0].answered);
  REQUIRE(checks[0].detail.find("Model unavailable") != std::string::npos);
  REQUIRE(checks[1].answered);
}

TEST_CASE("[model_check] one token is asked for, and it rides the probe",
          "[model_check]") {
  auto [http, mock] = MakeMockHttpClient();
  AnswerWithContent(*mock, "p");

  (void)llm::VerifyModels(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), EntriesOf({"m"}), http);

  REQUIRE(mock->last_body.find("\"max_tokens\":1") != std::string::npos);
}

TEST_CASE("[model_check] a model the catalogue needs a level for is not asked without one",
          "[model_check]") {
  auto [http, mock] = MakeMockHttpClient();
  int calls = 0;
  mock->simulate_response = [&calls](const std::string&, const std::string&,
                                     const std::vector<std::string>&,
                                     std::function<size_t(char*, size_t)> write_cb) {
    ++calls;
    const std::string frame = "data: {\"choices\":[{\"delta\":{\"content\":\"p\"}}]}\n\n";
    write_cb(const_cast<char*>(frame.data()), frame.size());
  };

  products::ModelEntry needs_level{"glm-5.1", {}};
  needs_level.caps.reasoning = products::ReasoningSupport{
      {products::ReasoningEffort::kLow, products::ReasoningEffort::kMedium,
       products::ReasoningEffort::kHigh},
      std::nullopt,
      false,
      true,
  };

  for (const std::optional<products::ReasoningEffort> level :
       {std::optional<products::ReasoningEffort>{},
        std::optional<products::ReasoningEffort>{products::ReasoningEffort::kOff}}) {
    calls = 0;
    products::ModelBinding cfg =
        ModelBindingOfType(products::ProductId::kWorkBuddy, "https://copilot.tencent.com/v2");
    cfg.reasoning.effort = level;

    const auto checks = llm::VerifyModels(cfg, {needs_level, products::ModelEntry{"m-one", {}}}, http);

    REQUIRE(checks.size() == 2);
    REQUIRE(checks[0].model == "glm-5.1");
    REQUIRE_FALSE(checks[0].answered);
    if (!level) {
      REQUIRE(checks[0].detail.find("reasoning effort") != std::string::npos);
      REQUIRE(checks[0].detail.find("low, medium, high") != std::string::npos);
    } else {
      REQUIRE(checks[0].detail.find("does not allow reasoning to be turned off") !=
              std::string::npos);
    }
    REQUIRE(checks[1].answered);
    REQUIRE(calls == 1);
  }
}

TEST_CASE("[model_check] a level the endpoint sets is what the probe carries",
          "[model_check]") {
  auto [http, mock] = MakeMockHttpClient();
  AnswerWithContent(*mock, "p");

  products::ModelBinding cfg =
      ModelBindingOfType(products::ProductId::kWorkBuddy, "https://copilot.tencent.com/v2");
  cfg.reasoning.effort = products::ReasoningEffort::kMedium;

  products::ModelEntry needs_level{"glm-5.1", {}};
  needs_level.caps.reasoning = products::ReasoningSupport{
      {products::ReasoningEffort::kMedium}, std::nullopt, false, true};

  const auto checks = llm::VerifyModels(cfg, {needs_level}, http);

  REQUIRE(checks[0].answered);
  REQUIRE(mock->last_body.find("\"reasoning_effort\":\"medium\"") != std::string::npos);
}

TEST_CASE("[model_check] the listing is rendered the one way, whichever command asked",
          "[model_check]") {
  const std::vector<products::ModelEntry> models = EntriesOf({"alpha", "the-active-model", "beta"});

  const std::string rendered =
      products::FormatModelList(models, "openai", "https://example.invalid/v1", "the-active-model");

  REQUIRE(rendered.find("3 model(s) reported by openai at https://example.invalid/v1") !=
          std::string::npos);
  REQUIRE(rendered.find("the-active-model (active)") != std::string::npos);
  REQUIRE(rendered.find("alpha (active)") == std::string::npos);
}

TEST_CASE("[model_check] a model outside the listing is still named as the active one",
          "[model_check]") {
  const std::string rendered =
      products::FormatModelList(EntriesOf({"alpha", "beta"}), "workbuddy", "https://x.invalid/v2",
                           "not-listed");

  REQUIRE(rendered.find("2 model(s) reported by workbuddy") != std::string::npos);
  REQUIRE(rendered.find("not-listed (active, not listed by this product)") != std::string::npos);
  REQUIRE(rendered.find("alpha (active)") == std::string::npos);
}

TEST_CASE("[model_check] a listing carrying a price says so beside the model", "[model_check]") {
  std::vector<products::ModelEntry> models = EntriesOf({"cheap"});
  models[0].caps.credits = "x0.06 credits";

  const std::string rendered =
      products::FormatModelList(models, "workbuddy", "https://x.invalid/v2", "cheap");

  REQUIRE(rendered.find("cheap (active)  x0.06 credits") != std::string::npos);
}

TEST_CASE("[model_check] a listing that names no model says so rather than heading nothing",
          "[model_check]") {
  const std::string rendered =
      products::FormatModelList({}, "ollama", "http://127.0.0.1:1", "whatever");

  REQUIRE(rendered == "No models reported by ollama at http://127.0.0.1:1");
}
