// SPDX-License-Identifier: GPL-3.0-only


#include <functional>
#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <memory>
#include <string>
#include <vector>

#include "pu/products/product.hpp"
#include "llm/protocols/chat_completions/provider.hpp"
#include "tests/mocks/mock_http_client.hpp"

namespace {

pu::ChatCompletionsProvider::Config ConfigWithUsage(pu::products::Billing billing) {
  pu::ChatCompletionsProvider::Config config;
  config.model = "test-model";
  config.billing = billing;
  return config;
}

std::vector<pu::ChatMessage> OneQuestion() {
  pu::ChatMessage message;
  message.id = 1;
  message.timestamp = "now";
  message.role = "user";
  message.SetText("Hi");
  return {message};
}

}  // namespace

TEST_CASE("A price is read only from the field the product names", "[openai][usage][billing]") {
  auto [mock_http, mock_ptr] = pu::tests::MakeMockHttpClient();
  const std::string body =
      R"(data: {"choices":[],"usage":{"prompt_tokens":12,"completion_tokens":3,"credit":0.05}})"
      "\n"
      "data: [DONE]\n";
  mock_ptr->simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::vector<char> buffer(body.begin(), body.end());
    cb(buffer.data(), buffer.size());
  };

  pu::ChatCompletionsProvider reporting(ConfigWithUsage({pu::products::BillingKind::kReported, "credit", "credits"}),
                               std::move(mock_http));
  auto priced = reporting.Chat(pu::ChatRequest(OneQuestion(), {}));
  REQUIRE(priced.usage.has_value());
  REQUIRE(priced.usage->cost.has_value());
  REQUIRE(priced.usage->cost->amount == 0.05);
  REQUIRE(priced.usage->cost->unit == "credits");
}

TEST_CASE("A product that reports no price leaves the cost absent", "[openai][usage][billing]") {
  auto [mock_http, mock_ptr] = pu::tests::MakeMockHttpClient();
  const std::string body =
      R"(data: {"choices":[],"usage":{"prompt_tokens":12,"completion_tokens":3,"credit":0.05}})"
      "\n"
      "data: [DONE]\n";
  mock_ptr->simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::vector<char> buffer(body.begin(), body.end());
    cb(buffer.data(), buffer.size());
  };

  pu::ChatCompletionsProvider silent(ConfigWithUsage({}), std::move(mock_http));
  auto result = silent.Chat(pu::ChatRequest(OneQuestion(), {}));

  REQUIRE(result.usage.has_value());
  REQUIRE_FALSE(result.usage->cost.has_value());
  REQUIRE(result.usage->prompt_tokens == 12);
}

TEST_CASE("A price that is not a number is not read as one", "[openai][usage][billing]") {
  auto [mock_http, mock_ptr] = pu::tests::MakeMockHttpClient();
  const std::string body =
      R"(data: {"choices":[],"usage":{"prompt_tokens":12,"credit":"0.05 credits"}})"
      "\n"
      "data: [DONE]\n";
  mock_ptr->simulate_response = [&](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    std::vector<char> buffer(body.begin(), body.end());
    cb(buffer.data(), buffer.size());
  };

  pu::ChatCompletionsProvider reporting(ConfigWithUsage({pu::products::BillingKind::kReported, "credit", "credits"}),
                               std::move(mock_http));
  auto result = reporting.Chat(pu::ChatRequest(OneQuestion(), {}));

  REQUIRE(result.usage.has_value());
  REQUIRE_FALSE(result.usage->cost.has_value());
}
