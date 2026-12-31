// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "llm/protocols/chat_completions/provider.hpp"
#include "tests/mocks/provider_harness.hpp"

#include "pu/core/provider_error.hpp"
#include <system_error>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <boost/json.hpp>

#include <string>
#include <vector>

using namespace pu;
using namespace pu::tests;

namespace {

using Harness = ProviderHarness<ChatCompletionsProvider, ChatCompletionsProvider::Config>;

ChatCompletionsProvider::Config ConfigWithTopP() {
  ChatCompletionsProvider::Config config;
  config.model = "moonshotai/kimi-k3.1-pro";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kChatCompletions;
  config.address = "https://api.openai.com/v1";
  config.top_p = 0.92f;
  return config;
}

constexpr const char* kRefusal =
    "HTTP error 400: Validation: `top_p` is fixed at 0.95 for this model; received 0.92. "
    "Omit `top_p` or set it to 0.95.";

void PlaySuccess(MockHttpClient& mock) {
  mock.simulate_response = [](const std::string&, const std::string&,
                              const std::vector<std::string>&,
                              std::function<size_t(char*, size_t)> cb) {
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"hi"}}]})"
                              "\n";
    cb(chunk.data(), chunk.size());
  };
}

}  // namespace

TEST_CASE("chat-completions sends configured penalties only when set", "[sampling]") {
  ChatCompletionsProvider::Config config;
  config.model = "nvidia/llama-3.3-nemotron-super-49b-v1";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kChatCompletions;
  config.address = "https://integrate.api.nvidia.com/v1";
  config.frequency_penalty = 0.25f;
  config.presence_penalty = -0.5f;
  Harness harness(config);
  PlaySuccess(harness.Mock());

  harness.Send();
  const boost::json::object body = harness.Body().as_object();
  REQUIRE(body.at("frequency_penalty").to_number<double>() == Catch::Approx(0.25));
  REQUIRE(body.at("presence_penalty").to_number<double>() == Catch::Approx(-0.5));

  config.frequency_penalty.reset();
  config.presence_penalty.reset();
  Harness unset(config);
  PlaySuccess(unset.Mock());
  unset.Send();
  REQUIRE_FALSE(unset.Body().as_object().contains("frequency_penalty"));
  REQUIRE_FALSE(unset.Body().as_object().contains("presence_penalty"));
}

TEST_CASE("a model that refuses a penalty is answered without it", "[sampling]") {
  ChatCompletionsProvider::Config config;
  config.model = "mistralai/mistral-large";
  config.api_key = "test-key";
  config.protocol = products::Protocol::kChatCompletions;
  config.address = "https://integrate.api.nvidia.com/v1";
  config.frequency_penalty = 0.4f;
  Harness harness(config);

  int calls = 0;
  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&,
                                         std::function<size_t(char*, size_t)> cb) {
    ++calls;
    if (calls == 1) {
      throw std::system_error{pu::core::provider_errc::provider_refused,
                              "HTTP error 400: `frequency_penalty` is not supported by this model"};
    }
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"hi"}}]})"
                              "\n";
    cb(chunk.data(), chunk.size());
  };

  const ChatResult result = harness.Send();
  REQUIRE(calls == 2);
  REQUIRE(result.Content() == "hi");
  REQUIRE(result.notice.find("frequency_penalty") != std::string::npos);
  REQUIRE_FALSE(harness.Body().as_object().contains("frequency_penalty"));
}

TEST_CASE("a model that refuses a sampling key is answered without it", "[sampling]") {
  Harness harness(ConfigWithTopP());

  int calls = 0;
  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    ++calls;
    if (calls == 1) throw std::system_error{pu::core::provider_errc::provider_refused, kRefusal};
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"hi"}}]})"
                              "\n";
    cb(chunk.data(), chunk.size());
  };

  const ChatResult result = harness.Send();

  REQUIRE(calls == 2);
  REQUIRE(result.Content() == "hi");
  REQUIRE(result.notice.find("top_p") != std::string::npos);
  REQUIRE_FALSE(harness.Body().as_object().contains("top_p"));
}

TEST_CASE("the key a model refused stays out for the rest of the turn", "[sampling]") {
  Harness harness(ConfigWithTopP());

  int calls = 0;
  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    ++calls;
    if (calls == 1) throw std::system_error{pu::core::provider_errc::provider_refused, kRefusal};
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"hi"}}]})"
                              "\n";
    cb(chunk.data(), chunk.size());
  };

  harness.Send();
  harness.Send();

  REQUIRE(calls == 3);
  REQUIRE_FALSE(harness.Body().as_object().contains("top_p"));
}

TEST_CASE("a refusal that names no sampling key is still a refusal", "[sampling]") {
  Harness harness(ConfigWithTopP());

  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&, std::function<size_t(char*, size_t)>) {
    throw std::system_error{pu::core::provider_errc::provider_refused, "HTTP error 400: maximum context length is 4096 tokens"};
  };

  REQUIRE_THROWS_AS(harness.Send(), std::system_error);
}

TEST_CASE("a refusal that names two sampling keys is not guessed at", "[sampling]") {
  Harness harness(ConfigWithTopP());

  int calls = 0;
  harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&, std::function<size_t(char*, size_t)>) {
    ++calls;
    throw std::system_error{pu::core::provider_errc::provider_refused, "HTTP error 400: temperature and top_p cannot both be set"};
  };

  REQUIRE_THROWS_AS(harness.Send(), std::system_error);
  REQUIRE(calls == 1);
}

TEST_CASE("an async model that refuses a sampling key is answered without it", "[sampling]") {
  Harness harness(ConfigWithTopP());

  int calls = 0;
    harness.Mock().simulate_response = [&](const std::string&, const std::string&,
                                         const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    ++calls;
    if (calls == 1) throw std::system_error{pu::core::provider_errc::provider_refused, kRefusal};
    std::string chunk = R"(data: {"choices":[{"delta":{"content":"hi"}}]})"
                              "\n";
    cb(chunk.data(), chunk.size());
  };

  const ChatResult result = harness.SendAsync();

  REQUIRE(calls == 2);
  REQUIRE(result.Content() == "hi");
  REQUIRE(result.notice.find("top_p") != std::string::npos);
  REQUIRE_FALSE(harness.Body().as_object().contains("top_p"));
}
