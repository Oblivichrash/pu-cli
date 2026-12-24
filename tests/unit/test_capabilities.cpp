// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "pu/llm/model_factory.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/products/profile.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "tests/mocks/test_helpers.hpp"

using namespace pu;
using namespace pu::tests;

TEST_CASE("[capabilities] a listing naming only an id reports no capability",
          "[capabilities]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, std::string("{\"data\":[{\"id\":\"plain\"},{\"id\":\"other\"}]}")};
  };

  const products::OpenAICompatibleModelLister lister;
  const std::vector<products::ModelEntry> models =
      lister.ListModels("https://x.example/v1", "", *mock);

  REQUIRE(models.size() == 2);
  REQUIRE(models[0].id == "plain");
  REQUIRE_FALSE(models[0].caps.supports_tools.has_value());
  REQUIRE_FALSE(models[0].caps.reasoning.has_value());
  REQUIRE_FALSE(models[0].caps.max_input_tokens.has_value());
}

TEST_CASE("[capabilities] an ollama name is the id and carries no capability",
          "[capabilities]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, std::string("{\"models\":[{\"name\":\"gpt-oss:20b\"}]}")};
  };

  const products::OllamaNativeModelLister lister;
  const std::vector<products::ModelEntry> models =
      lister.ListModels("http://localhost:11434", "", *mock);

  REQUIRE(models.size() == 1);
  REQUIRE(models[0].id == "gpt-oss:20b");
  REQUIRE_FALSE(models[0].caps.reasoning.has_value());
}

TEST_CASE("[capabilities] nim reads hosted model metadata and drops decision-only models",
          "[capabilities]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[
      {"id":"moonshotai/kimi-k3.1-pro","object":"model","created":735790403,
       "owned_by":"moonshotai","context_window":1048576,"model_type":"vlm",
       "supports_structured_output":true,"supports_thinking":true,"supports_tools":true},
      {"id":"nvidia/nemotron-3.5-decision-8b","object":"model","created":735790403,
       "owned_by":"nvidia","supported_endpoints":["/v1/decisions","/v1/systemone"]},
      {"id":"nvidia/nemotron-3.5-embed-1b","object":"model","model_type":"embedding"},
      {"id":"plain/chat","object":"model","owned_by":"plain"}
    ]})"};
  };

  const products::ModelBinding endpoint = ModelBindingOfType(
      products::ProductId::kNim, "https://integrate.api.nvidia.com/v1");
  const std::vector<products::ModelEntry> models = llm::ListModels(endpoint, *mock);

  REQUIRE(models.size() == 2);
  REQUIRE(models[0].id == "moonshotai/kimi-k3.1-pro");
  REQUIRE(models[0].caps.supports_tools == true);
  REQUIRE(models[0].caps.supports_structured_output == true);
  REQUIRE(models[0].caps.supports_thinking == true);
  REQUIRE(models[0].caps.max_input_tokens == 1048576);
  REQUIRE(models[0].caps.supported_endpoints.empty());
  REQUIRE(models[1].id == "plain/chat");
  REQUIRE_FALSE(models[1].caps.supports_tools.has_value());
  REQUIRE(products::UnreadCatalogueKeys(endpoint, models) ==
          std::vector<std::string>{"created (1)", "object (2)", "owned_by (2)"});
}

TEST_CASE("[capabilities] nim capability rendering reports the hosted fields", "[caps]") {
  products::ModelEntry entry;
  entry.id = "moonshotai/kimi-k3.1-pro";
  entry.caps.supports_tools = true;
  entry.caps.supports_structured_output = true;
  entry.caps.supports_thinking = true;
  entry.caps.max_input_tokens = 1048576;

  const std::string rendered =
      products::FormatModelList({entry}, "nim", "https://integrate.api.nvidia.com/v1", "",
                           products::ListingDetail::kCaps);
  REQUIRE(rendered.find("tools") != std::string::npos);
  REQUIRE(rendered.find("structured") != std::string::npos);
  REQUIRE(rendered.find("thinking") != std::string::npos);
  REQUIRE(rendered.find("max-in=1048576") != std::string::npos);
}

TEST_CASE("[capabilities] ProfileOf carries supported_endpoints for admission", "[capabilities]") {
  products::ModelEntry entry;
  entry.id = "moonshotai/kimi-k3.1-pro";
  entry.caps.supported_endpoints = {"/v1/chat/completions", "/v1/responses"};
  entry.caps.supports_tools = true;

  const products::ModelProfile profile = products::ProfileOf(entry);
  REQUIRE(profile.supported_endpoints ==
          std::vector<std::string>{"/v1/chat/completions", "/v1/responses"});
  REQUIRE(profile.images == std::nullopt);
  REQUIRE(profile.max_input_tokens == std::nullopt);
}

TEST_CASE("[capabilities] ProfileOf leaves supported_endpoints absent when unset", "[capabilities]") {
  products::ModelEntry entry;
  entry.id = "plain/chat";

  const products::ModelProfile profile = products::ProfileOf(entry);
  REQUIRE(profile.supported_endpoints.empty());
}
