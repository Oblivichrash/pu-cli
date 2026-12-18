// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "pu/model/model_binding.hpp"
#include "pu/model/product.hpp"
#include "pu/llm/route_adapter.hpp"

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
    "model": "example-model"
  })");
  model::ModelBinding binding;
  model::ReadModelBindingFields(binding, value);
  REQUIRE(binding.product == model::ProductId::kOpenAI);
  REQUIRE(binding.protocol == model::Protocol::kChatCompletions);
  REQUIRE(binding.address == "https://models.example.test/v1");
}

TEST_CASE("Every product declares a unique route matrix", "[product][registry]") {
  std::set<std::string> names;
  for (const model::Product& product : model::Products()) {
    REQUIRE_FALSE(product.name.empty());
    REQUIRE_FALSE(product.api_key_env.empty());
    REQUIRE(names.insert(std::string(product.name)).second);
    REQUIRE_FALSE(product.routes.empty());

    std::set<model::Protocol> protocols;
    for (const model::RouteSpec& route : product.routes) {
      REQUIRE_FALSE(route.default_address.empty());
      REQUIRE(protocols.insert(route.protocol).second);
      REQUIRE(model::RouteSpecFor(product.id, route.protocol).protocol == route.protocol);
    }
  }
}

TEST_CASE("Every declared product route is resolvable by product id", "[product][registry]") {
  for (const model::Product& product : model::Products()) {
    REQUIRE(model::ProductForId(product.id).name == product.name);
    REQUIRE(model::FindProduct(product.name) == &product);
    for (const model::RouteSpec& route : product.routes) {
      REQUIRE(model::CarriesProtocol(product.id, route.protocol));
    }
  }
}

TEST_CASE("A product refuses every protocol it does not declare", "[product][registry]") {
  for (const model::Product& product : model::Products()) {
    for (int i = 0; i < model::kProtocolCount; ++i) {
      const auto protocol = static_cast<model::Protocol>(i);
      bool declared = false;
      for (const model::RouteSpec& route : product.routes) {
        if (route.protocol == protocol) declared = true;
      }
      if (declared) continue;
      REQUIRE_THROWS_AS(model::RouteSpecFor(product.id, protocol), std::system_error);
    }
  }
}
TEST_CASE("Every product route owns an adapter that matches its reasoning control",
          "[product][registry]") {
  for (const model::Product& product : model::Products()) {
    for (const model::RouteSpec& route : product.routes) {
      REQUIRE(route.make_adapter != nullptr);
      const std::shared_ptr<llm::RouteAdapter> adapter =
          model::RouteAdapterFor(product.id, route.protocol);
      REQUIRE(adapter != nullptr);
      if (route.reasoning_control == model::ReasoningControl::kEffort) {
        REQUIRE_FALSE(adapter->FallbackEfforts().empty());
        model::ReasoningOptions options;
        options.effort = model::ReasoningEffort::kHigh;
        const model::NativeReasoning resolved =
            adapter->ResolveReasoning(options, model::ModelProfile{});
        REQUIRE(resolved.kind == model::NativeReasoning::Kind::kEffort);
        REQUIRE(resolved.native_word == "high");
      } else if (route.reasoning_control == model::ReasoningControl::kBudget) {
        REQUIRE(adapter->FallbackEfforts().empty());
        model::ReasoningOptions options;
        options.budget_tokens = 4096;
        const model::NativeReasoning resolved =
            adapter->ResolveReasoning(options, model::ModelProfile{});
        REQUIRE(resolved.kind == model::NativeReasoning::Kind::kBudget);
        REQUIRE(resolved.budget_tokens == 4096);
      } else {
        REQUIRE(adapter->FallbackEfforts().empty());
      }
    }
  }
}
