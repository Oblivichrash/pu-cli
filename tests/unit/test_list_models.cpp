// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/error.hpp"
#include "pu/llm/error.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "pu/model/model_binding.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/cli/models_command.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "tests/mocks/test_helpers.hpp"

using namespace pu;
using namespace pu::tests;

namespace {

bool HasHeader(const std::vector<std::string>& headers, const std::string& name) {
  return std::any_of(headers.begin(), headers.end(), [&name](const std::string& header) {
    return header.rfind(name + ":", 0) == 0;
  });
}

std::vector<std::string> IdsOf(const std::vector<model::ModelEntry>& entries) {
  std::vector<std::string> ids;
  ids.reserve(entries.size());
  for (const model::ModelEntry& entry : entries) ids.push_back(entry.id);
  return ids;
}

class QuietStdout {
 public:
  QuietStdout() : saved_(std::cout.rdbuf(sink_.rdbuf())) {}
  ~QuietStdout() { std::cout.rdbuf(saved_); }
  QuietStdout(const QuietStdout&) = delete;
  QuietStdout& operator=(const QuietStdout&) = delete;

 private:
  std::ostringstream sink_;
  std::streambuf* saved_;
};

int VerifyAgainst(const std::vector<std::string>& ids, int fail_at) {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [&ids](const std::string&, const std::vector<std::string>&) {
    std::string body = "{\"data\":[";
    for (std::size_t i = 0; i < ids.size(); ++i) {
      if (i > 0) body += ",";
      body += "{\"id\":\"" + ids[i] + "\"}";
    }
    body += "]}";
    return pu::http::Response{200, body};
  };
  int calls = 0;
  mock->simulate_response = [&calls, fail_at](const std::string&, const std::string&,
                                              const std::vector<std::string>&,
                                              pu::http::WriteCallback write_cb) {
    ++calls;
    if (fail_at != 0 && calls == fail_at) throw std::system_error{pu::llm::errc::provider_refused, "HTTP error 400: unavailable"};
    const std::string frame = "data: {\"choices\":[{\"delta\":{\"content\":\"p\"}}]}\n\n";
    write_cb(const_cast<char*>(frame.data()), frame.size());
  };

  cli::ModelsOptions options;
  options.verify = true;
  const QuietStdout quiet;
  return cli::RunModels(options, ModelBindingOfType(model::ProductId::kOpenAI,
                                                     "https://x.example/v1"),
                              *http, http, "", "");
}

}  // namespace

TEST_CASE("[list_models] ollama reads /api/tags and the models' names", "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"models":[{"name":"gpt-oss:20b"},{"name":"q:2b"}]})"};
  };

  const auto models = llm::ListModels(
      ModelBindingOfType(model::ProductId::kOllama, "http://localhost:11434"), *mock);
  REQUIRE(IdsOf(models) == std::vector<std::string>{"gpt-oss:20b", "q:2b"});
  REQUIRE(mock->last_get_url == "http://localhost:11434/api/tags");
}

TEST_CASE("[list_models] openai reads /models and the data array's ids", "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[{"id":"org/one"},{"id":"org/two"}]})"};
  };

  const auto models = llm::ListModels(
      ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1"), *mock);
  REQUIRE(IdsOf(models) == std::vector<std::string>{"org/one", "org/two"});
  REQUIRE(mock->last_get_url == "https://x.example/v1/models");
}

TEST_CASE("[list_models] ollama chat-completions reads the cloud catalogue with a bearer key",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[{"id":"cloud/one"},{"id":"cloud/two"}]})"};
  };

  const auto models = llm::ListModels(
      ModelBindingOnProtocol(model::ProductId::kOllama, model::Protocol::kChatCompletions,
                            "https://ollama.com/v1", "cloud-secret"),
      *mock);
  REQUIRE(IdsOf(models) == std::vector<std::string>{"cloud/one", "cloud/two"});
  REQUIRE(mock->last_get_url == "https://ollama.com/v1/models");
  REQUIRE(mock->last_headers.size() == 1);
  REQUIRE(mock->last_headers[0] == "Authorization: Bearer cloud-secret");
}

TEST_CASE("[list_models] a model's own effort levels are what the listing reports",
          "[list_models]") {
  // A product that publishes the levels its template renders is the only source of
  // them; nothing in this build keeps a second list beside it.
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[
      {"id":"reasoning","reasoning_effort_levels":["none","minimal","low","medium","high","xhigh","max"]},
      {"id":"plain"}
    ]})"};
  };

  const auto models = llm::ListModels(
      ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1"), *mock);
  REQUIRE(models.size() == 2);
  REQUIRE(models[0].caps.efforts ==
          std::vector<std::string>{"none", "minimal", "low", "medium", "high", "xhigh", "max"});
  REQUIRE(models[1].caps.efforts.empty());
}

TEST_CASE("[list_models] a declared window is read when no capability field named one",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[
      {"id":"with-window","context_window":8192},
      {"id":"without-window"}
    ]})"};
  };

  const auto models = llm::ListModels(
      ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1"), *mock);
  REQUIRE(models.size() == 2);
  REQUIRE(models[0].caps.max_input_tokens == 8192);
  REQUIRE(models[1].caps.max_input_tokens == 0);
}

TEST_CASE("[list_models] a schema's own display names feed the label and the summary",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[
      {"id":"one","display_name":"Model One","blurb":"The first","credits":"x1"}
    ]})"};
  };

  model::ModelBinding endpoint = ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1");
  const model::CatalogShape named{
      .container = "data",
      .id_key = "id",
      .credits = "credits",
      .name_key = "display_name",
      .description_keys = {"blurb"},
  };
  const auto models = llm::ListModels(endpoint, *mock, named);
  REQUIRE(models.size() == 1);
  REQUIRE(models[0].label == "one - Model One * x1");
  REQUIRE(models[0].summary == "The first");

  const auto plain = llm::ListModels(endpoint, *mock);
  REQUIRE(plain[0].label.empty());
  REQUIRE(plain[0].summary.empty());
  const std::vector<std::string> unread = llm::UnreadCatalogueKeys(endpoint, plain);
  REQUIRE(std::find(unread.begin(), unread.end(), "display_name (1)") != unread.end());
}

TEST_CASE("[list_models] an api key rides the request as a bearer header", "[list_models]") {  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[]})"};
  };

  (void)llm::ListModels(
      ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1", "nvapi-secret"),
      *mock);
  REQUIRE(mock->last_headers.size() == 1);
  REQUIRE(mock->last_headers[0] == "Authorization: Bearer nvapi-secret");
}

TEST_CASE("[list_models] a listing that names no model is empty, not an error",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"models": null})"};
  };

  const auto models = llm::ListModels(
      ModelBindingOfType(model::ProductId::kOllama, "http://localhost:11434"), *mock);
  REQUIRE(models.empty());
}

TEST_CASE("[list_models] a body that does not parse is an Error, not a crash",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, "404 page not found"};
  };

  REQUIRE_THROWS_AS(llm::ListModels(
                        ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1"),
                        *mock),
                    std::system_error);
}

TEST_CASE("[list_models] workbuddy offers the account's catalogue, then what only an agent lists",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  const std::string body =
      "{\"code\":0,\"data\":{"
      "\"agents\":[{\"name\":\"cli\",\"models\":[\"glm-5.2\",\"hy3\"]}],"
      "\"models\":[{\"id\":\"glm-5.2\"},{\"id\":\"hunyuan-image-alpha\"}]}}";
  mock->simulate_get = [body](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, body};
  };

  const std::string address = model::DefaultAddressFor(model::ProductId::kWorkBuddy);
  const auto models =
      llm::ListModels(ModelBindingOfType(model::ProductId::kWorkBuddy, address), *mock);

  REQUIRE(mock->last_get_url == "https://www.workbuddy.cn/v3/config");
  REQUIRE(IdsOf(models) ==
          std::vector<std::string>{"glm-5.2", "hunyuan-image-alpha", "hy3"});
  REQUIRE(HasHeader(mock->last_headers, "User-Agent"));
  REQUIRE(HasHeader(mock->last_headers, "X-User-Id"));
}

TEST_CASE("[list_models] a model in both workbuddy lists keeps the wider entry's capabilities",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  const std::string body =
      "{\"data\":{"
      "\"agents\":[{\"models\":[\"glm-5.2\"]}],"
      "\"models\":[{\"id\":\"glm-5.2\",\"maxInputTokens\":128000,\"credits\":\"0.5\"}]}}";
  mock->simulate_get = [body](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, body};
  };

  const auto models = llm::ListModels(
      ModelBindingOfType(model::ProductId::kWorkBuddy, model::DefaultAddressFor(model::ProductId::kWorkBuddy)),
      *mock);
  REQUIRE(IdsOf(models) == std::vector<std::string>{"glm-5.2"});
  REQUIRE(models.at(0).caps.max_input_tokens == 128000);
  REQUIRE(models.at(0).caps.credits == "0.5");
}

TEST_CASE("[list_models] workbuddy with both lists null is an empty listing, not a refusal",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  const std::string body =
      "{\"code\":0,\"msg\":\"OK\",\"data\":{\"agent\":{\"agents\":null},\"models\":null,"
      "\"mcp\":{\"enableFilterCount\":0}}}";
  mock->simulate_get = [body](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, body};
  };

  const auto models = llm::ListModels(
      ModelBindingOfType(model::ProductId::kWorkBuddy, model::DefaultAddressFor(model::ProductId::kWorkBuddy)),
      *mock);
  REQUIRE(models.empty());
}

TEST_CASE("[list_models] a workbuddy key rides the config read too", "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  const std::string body = "{\"data\":{\"agents\":[{\"models\":[]}]}}";
  mock->simulate_get = [body](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, body};
  };

  (void)llm::ListModels(
      ModelBindingOfType(model::ProductId::kWorkBuddy, "https://copilot.tencent.com/v2", "ck_x"),
      *mock);
  REQUIRE(HasHeader(mock->last_headers, "Authorization"));
}

TEST_CASE("[list_models] a container the answer does not carry is a refusal naming what it had",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"models_here":[{"name":"x"}]})"};
  };

  // A shape refusal is a bad answer, not an outage: the cache keeps nothing, so
  // the second call reaches the wire again and names the same keys.
  for (int call = 0; call < 2; ++call) {
    try {
      (void)llm::ListModels(ModelBindingOfType(model::ProductId::kOpenAI,
                                              "https://x.example/v1"),
                            *mock);
      REQUIRE_FALSE("a shapeless listing answered" == nullptr);
    } catch (const std::system_error& e) {
      const std::string message = e.what();
      REQUIRE(message.find("\"data\"") != std::string::npos);
      REQUIRE(message.find("models_here") != std::string::npos);
    }
  }
}

TEST_CASE("[list_models] a container holding null is an empty listing, not a mismatch",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":null})"};
  };

  const auto models = llm::ListModels(
      ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1"), *mock);
  REQUIRE(models.empty());
}

TEST_CASE("[list_models] --verify succeeds only when every model answered", "[list_models]") {
  REQUIRE(VerifyAgainst({"m-one", "m-two"}, 0) == 0);
  REQUIRE(VerifyAgainst({"m-one", "dead"}, 2) == 2);
}

TEST_CASE("[list_models] a listing that never arrives throws what the caller maps to 2",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&)
      -> pu::http::Response { throw std::system_error{pu::core::errc::timed_out, "HTTP connect timed out after 10s"}; };

  cli::ModelsOptions options;
  options.verify = true;
  const QuietStdout quiet;
  REQUIRE_THROWS_AS(llm::ListModels(ModelBindingOfType(model::ProductId::kOpenAI,
                                                  "https://x.example/v1"),
                                    *mock),
                    std::system_error);
  REQUIRE_THROWS_AS(cli::RunModels(options,
                                         ModelBindingOfType(model::ProductId::kOpenAI,
                                                       "https://x.example/v1"),
                                         *http, http, "", ""),
                    std::system_error);
}

TEST_CASE("[list_models] --verify asks every model, so one refusal does not end the run",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[{"id":"dead"},{"id":"live"}]})"};
  };
  int posts = 0;
  mock->simulate_response = [&posts](const std::string&, const std::string&,
                                     const std::vector<std::string>&,
                                     pu::http::WriteCallback write_cb) {
    ++posts;
    if (posts == 1) throw std::system_error{pu::llm::errc::provider_refused, "HTTP error 400: Model unavailable"};
    const std::string frame = "data: {\"choices\":[{\"delta\":{\"content\":\"p\"}}]}\n\n";
    write_cb(const_cast<char*>(frame.data()), frame.size());
  };

  cli::ModelsOptions options;
  options.verify = true;
  const QuietStdout quiet;
  const int code = cli::RunModels(
      options, ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1"), *http, http,
      "", "");

  REQUIRE(posts == 2);
  REQUIRE(code == 2);
}

TEST_CASE("[list_models] --entry with no table to copy from is a usage error",
          "[list_models]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[{"id":"org/one"}]})"};
  };

  cli::ModelsOptions options;
  options.shape = cli::ModelShape::kEntry;
  options.entry_id = "org/one";
  const QuietStdout quiet;
  const int code = cli::RunModels(
      options, ModelBindingOfType(model::ProductId::kOpenAI, "https://x.example/v1"), *http, http,
      "", "");

  REQUIRE(code == 1);
}
