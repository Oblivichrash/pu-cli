// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "pu/model/model_binding.hpp"
#include "pu/model/product.hpp"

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
