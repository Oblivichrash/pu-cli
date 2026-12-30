// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "pu/products/model_binding.hpp"
#include "pu/products/product.hpp"
#include "pu/products/route_adapter.hpp"

#include <set>
#include <string>
#include <system_error>

using namespace pu;


TEST_CASE("An OpenAI-compatible service uses the OpenAI route with a custom address",
          "[product][registry]") {
  const boost::json::value value = boost::json::parse(R"({
    "product": "openai",
    "protocol": "chat-completions",
    "address": "https://models.example.test/v1",
    "model": "example-model",
    "context_window": 8192
  })");
  products::ModelBinding binding;
  products::ReadModelBindingFields(binding, value);
  REQUIRE(binding.product == products::ProductId::kOpenAI);
  REQUIRE(binding.protocol == products::Protocol::kChatCompletions);
  REQUIRE(binding.address == "https://models.example.test/v1");
}

TEST_CASE("Every product declares a unique route matrix", "[product][registry]") {
  std::set<std::string> names;
  for (const products::Product& product : products::Products()) {
    REQUIRE_FALSE(product.name.empty());
    REQUIRE_FALSE(product.api_key_env.empty());
    REQUIRE(names.insert(std::string(product.name)).second);
    REQUIRE_FALSE(product.routes.empty());

    std::set<products::Protocol> protocols;
    for (const products::RouteSpec& route : product.routes) {
      REQUIRE_FALSE(route.default_address.empty());
      REQUIRE(protocols.insert(route.protocol).second);
      REQUIRE(products::RouteSpecFor(product.id, route.protocol).protocol == route.protocol);
    }
  }
}

TEST_CASE("Every declared product route is resolvable by product id", "[product][registry]") {
  for (const products::Product& product : products::Products()) {
    REQUIRE(products::ProductForId(product.id).name == product.name);
    REQUIRE(products::FindProduct(product.name) == &product);
    for (const products::RouteSpec& route : product.routes) {
      REQUIRE(products::CarriesProtocol(product.id, route.protocol));
    }
  }
}

TEST_CASE("A product refuses every protocol it does not declare", "[product][registry]") {
  for (const products::Product& product : products::Products()) {
    for (int i = 0; i < products::kProtocolCount; ++i) {
      const auto protocol = static_cast<products::Protocol>(i);
      bool declared = false;
      for (const products::RouteSpec& route : product.routes) {
        if (route.protocol == protocol) declared = true;
      }
      if (declared) continue;
      REQUIRE_THROWS_AS(products::RouteSpecFor(product.id, protocol), std::system_error);
    }
  }
}
TEST_CASE("Every product route owns an adapter that matches its reasoning control",
          "[product][registry]") {
  for (const products::Product& product : products::Products()) {
    for (const products::RouteSpec& route : product.routes) {
      REQUIRE(route.make_adapter != nullptr);
      const std::shared_ptr<products::RouteAdapter> adapter =
          products::RouteAdapterFor(product.id, route.protocol);
      REQUIRE(adapter != nullptr);
      if (route.reasoning_control == products::ReasoningControl::kEffort) {
        REQUIRE_FALSE(adapter->FallbackEfforts().empty());
        products::ReasoningOptions options;
        options.effort = products::ReasoningEffort::kHigh;
        const products::NativeReasoning resolved =
            adapter->ResolveReasoning(options, products::ModelProfile{});
        REQUIRE(resolved.kind == products::NativeReasoning::Kind::kEffort);
        REQUIRE(resolved.native_word == "high");
      } else if (route.reasoning_control == products::ReasoningControl::kBudget) {
        REQUIRE(adapter->FallbackEfforts().empty());
        products::ReasoningOptions options;
        options.budget_tokens = 4096;
        const products::NativeReasoning resolved =
            adapter->ResolveReasoning(options, products::ModelProfile{});
        REQUIRE(resolved.kind == products::NativeReasoning::Kind::kBudget);
        REQUIRE(resolved.budget_tokens == 4096);
      } else {
        REQUIRE(adapter->FallbackEfforts().empty());
      }
    }
  }
}
