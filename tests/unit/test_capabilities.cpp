// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "pu/llm/model_listing.hpp"
#include "tests/mocks/mock_http_client.hpp"

using namespace pu;
using namespace pu::tests;

TEST_CASE("[capabilities] a listing naming only an id reports no capability",
          "[capabilities]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, std::string("{\"data\":[{\"id\":\"plain\"},{\"id\":\"other\"}]}")};
  };

  const llm::OpenAICompatibleModelLister lister;
  const std::vector<model::ModelEntry> models =
      lister.ListModels("https://x.example/v1", "", *mock);

  REQUIRE(models.size() == 2);
  REQUIRE(models[0].id == "plain");
  REQUIRE_FALSE(models[0].caps.supports_tools);
  REQUIRE_FALSE(models[0].caps.only_reasoning);
  REQUIRE(models[0].caps.efforts.empty());
  REQUIRE(models[0].caps.max_input_tokens == 0);
}

TEST_CASE("[capabilities] an ollama name is the id and carries no capability",
          "[capabilities]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, std::string("{\"models\":[{\"name\":\"gpt-oss:20b\"}]}")};
  };

  const llm::OllamaNativeModelLister lister;
  const std::vector<model::ModelEntry> models =
      lister.ListModels("http://localhost:11434", "", *mock);

  REQUIRE(models.size() == 1);
  REQUIRE(models[0].id == "gpt-oss:20b");
  REQUIRE_FALSE(models[0].caps.supports_reasoning);
}
