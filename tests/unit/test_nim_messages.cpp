// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "llm/protocols/messages/provider.hpp"


#include "pu/core/json.hpp"
#include "pu/llm/model_factory.hpp"
#include "tests/mocks/provider_harness.hpp"

#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace pu;
using namespace pu::tests;

namespace {

using Harness = ProviderHarness<MessagesProvider, MessagesProvider::Config>;

MessagesProvider::Config RemoteConfig() {
  MessagesProvider::Config config;
  config.model = "nvidia/nemotron-4-340b-instruct";
  config.api_key = "test-key";
  config.auth = pu::core::AnthropicAuth();
  config.protocol = products::Protocol::kMessages;
  config.address = "https://integrate.api.nvidia.com/v1";
  config.max_tokens = 1024;
  return config;
}

bool HasHeader(const std::vector<std::string>& headers, const std::string& wanted) {
  for (const std::string& header : headers) {
    if (header == wanted) return true;
  }
  return false;
}

}  // namespace

TEST_CASE("NIM messages route posts to /messages with Anthropic auth headers",
          "[nim][messages]") {
  Harness harness(RemoteConfig());
  harness.Send();

  REQUIRE(HasHeader(harness.Mock().last_headers, "x-api-key: test-key"));
  REQUIRE(HasHeader(harness.Mock().last_headers, "anthropic-version: 2023-06-01"));
  bool has_bearer = false;
  for (const std::string& header : harness.Mock().last_headers) {
    if (header.rfind("Authorization: Bearer", 0) == 0) has_bearer = true;
  }
  REQUIRE_FALSE(has_bearer);
  REQUIRE(harness.Mock().last_url == "https://integrate.api.nvidia.com/v1/messages");
}

TEST_CASE("NIM messages route is resolvable through RouteAdapterFor",
          "[nim][messages]") {
  auto adapter = products::RouteAdapterFor(
      products::ProductId::kNim, products::Protocol::kMessages);
  REQUIRE(adapter != nullptr);

  const auto listing = adapter->MakeListing();
  REQUIRE(listing != nullptr);
}

TEST_CASE("NIM messages route carries no reasoning fallback efforts",
          "[nim][messages]") {
  auto adapter = products::RouteAdapterFor(
      products::ProductId::kNim, products::Protocol::kMessages);
  REQUIRE(adapter->FallbackEfforts().empty());
}
