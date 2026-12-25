// SPDX-License-Identifier: GPL-3.0-only
#include <functional>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_vector.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "pu/products/model_binding.hpp"
#include "llm/field_capture.hpp"
#include "products/listing_probe.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "tests/mocks/test_helpers.hpp"

using namespace pu;
using namespace pu::tests;

namespace {

const char* kOpenAIStream =
    "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"content\":\"pong\","
    "\"reasoning_content\":\"thinking\"},\"finish_reason\":null}]}\n"
    "\n"
    "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":3,\"prompt_tokens_details\":"
    "{\"cached_tokens\":2},\"comp"
    "data: letion_tokens\":1,\"total_tokens\":4,\"credit\":9}}\n"
    "\n"
    "data: [DONE]\n";

const char* kOllamaStream =
    "{\"model\":\"the-model\",\"message\":{\"role\":\"assistant\",\"content\":\"pong\"}}\n";

bool HasHeader(const std::vector<std::string>& headers, const std::string& wanted) {
  return std::find(headers.begin(), headers.end(), wanted) != headers.end();
}

}  // namespace

TEST_CASE("[probe] an openai stream names its fields at each level", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string raw = kOpenAIStream;
    std::string copy = raw; cb(copy.data(), copy.size());
  };

  const llm::FieldCapture report =
      llm::CaptureFields(ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock,
                       "Say the single word: pong", std::nullopt);

  REQUIRE(mock->last_url == "https://x.example/v1/chat/completions");
  REQUIRE(report.stream_parsed);
  REQUIRE(report.frames == 2);
  REQUIRE(report.keys.at("delta").count("reasoning_content") == 1);
  REQUIRE(report.keys.at("usage").count("total_tokens") == 1);
  REQUIRE(report.keys.at("usage").count("prompt_tokens") == 1);
  REQUIRE(report.keys.at("usage.prompt_tokens_details").count("cached_tokens") == 1);
}

TEST_CASE("[probe] an ollama stream reads its own shape", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string raw = kOllamaStream;
    std::string copy = raw; cb(copy.data(), copy.size());
  };

  const llm::FieldCapture report =
      llm::CaptureFields(ModelBindingOfType(products::ProductId::kOllama, "http://localhost:11434"), *mock,
                       "Say the single word: pong", std::nullopt);

  REQUIRE(mock->last_url == "http://localhost:11434/api/chat");
  REQUIRE(report.frames == 1);
  REQUIRE(report.keys.at("message").count("content") == 1);
}

TEST_CASE("[probe] a stream no frame of which parses says so", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string raw = "<html>product error</html>\n";
    std::string copy = raw; cb(copy.data(), copy.size());
  };

  const llm::FieldCapture report =
      llm::CaptureFields(ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock,
                       "Say the single word: pong", std::nullopt);

  REQUIRE_FALSE(report.stream_parsed);
  REQUIRE(report.frames == 0);
  REQUIRE(report.http_status == 200);
  REQUIRE(report.bytes == std::string("<html>product error</html>\n").size());
  REQUIRE(report.error == "no frame of " + std::to_string(report.bytes) + " bytes parsed");

  const std::string text = llm::FormatFieldCapture(report);
  REQUIRE(text.find("http 200") != std::string::npos);
  REQUIRE(text.find("bytes parsed") != std::string::npos);
}

TEST_CASE("[probe] an empty answer says the product sent nothing", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, std::function<size_t(char*, size_t)>) {};

  const llm::FieldCapture report =
      llm::CaptureFields(ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock,
                       "Say the single word: pong", std::nullopt);

  REQUIRE(report.http_status == 200);
  REQUIRE(report.bytes == 0);
  REQUIRE(report.error == "the product answered no bytes");
}

TEST_CASE("[probe] the raw stream lands where --out names", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string raw = kOpenAIStream;
    std::string copy = raw; cb(copy.data(), copy.size());
  };

  const auto path = std::filesystem::temp_directory_path() / "pu_probe_test.raw";
  std::filesystem::remove(path);

  llm::CaptureFields(ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock,
                   "Say the single word: pong", path.string());

  REQUIRE(std::filesystem::file_size(path) == std::string(kOpenAIStream).size());
  std::filesystem::remove(path);
}

TEST_CASE("[probe] a listing is walked the way its shape reads it", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{
        200, R"({"object":"list","data":[
          {"id":"m-one","owned_by":"product","context_window":4096,"effort":{"default_level":"high"}},
          {"id":"m-two","owned_by":"product"}
        ]})"};
  };

  const products::ListingReport report = products::ProbeListing(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE(report.parsed);
  REQUIRE(report.http_status == 200);
  REQUIRE(report.entries == 2);
  REQUIRE(report.url == "https://x.example/v1/models");
  REQUIRE(report.keys.at("top-level").count("data") == 1);
  REQUIRE(report.keys.at("entry").count("context_window") == 1);
  REQUIRE(report.keys.at("entry.effort").count("default_level") == 1);
}

TEST_CASE("[probe] a listing is asked for the names its shape reads", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{
        200, R"({"data":[{"id":"m","reasoning_effort_levels":["low","high"]}]})"};
  };

  const products::ListingReport report = products::ProbeListing(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE(report.shape_fields_absent.empty());
}

TEST_CASE("[probe] a listing that is not JSON says so rather than reporting an empty shape",
          "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, "<html>not json</html>"};
  };

  const products::ListingReport report = products::ProbeListing(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE_FALSE(report.parsed);
  REQUIRE(report.error.find("does not parse as JSON") != std::string::npos);
  REQUIRE(report.shape_fields_absent.empty());
}

TEST_CASE("[probe] both report types answer success by whether the answer parsed", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string frame =
        "data: {\"choices\":[{\"delta\":{\"text\":\"hi\"},\"stop_reason\":\"stop\"}]}\n\n"
        "data: [DONE]\n\n";
    cb(const_cast<char*>(frame.data()), frame.size());
  };
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[{"id":"m"}]})"};
  };

  const llm::FieldCapture capture = llm::CaptureFields(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock, "hi",
      std::nullopt);
  const products::ListingReport listing =
      products::ProbeListing(ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE(capture.stream_parsed);
  REQUIRE(capture.Succeeded());
  REQUIRE(listing.parsed);
  REQUIRE(listing.Succeeded());
}

TEST_CASE("[probe] a report of nothing that parsed is a failure on both paths", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
    const std::string raw = "<html>product error</html>\n";
    std::string copy = raw; cb(copy.data(), copy.size());
  };
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, "not json either"};
  };

  const llm::FieldCapture capture = llm::CaptureFields(
      ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock, "hi",
      std::nullopt);
  const products::ListingReport listing =
      products::ProbeListing(ModelBindingOfType(products::ProductId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE_FALSE(capture.Succeeded());
  REQUIRE_FALSE(listing.Succeeded());
}

TEST_CASE("[probe] probe headers use the route's auth scheme", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> cb) {
    const std::string frame =
        "event: message_stop\n"
        "data: {\"type\":\"message_stop\"}\n\n";
    std::string copy = frame;
    cb(copy.data(), copy.size());
  };
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[]})"};
  };

  const products::ModelBinding messages =
      ModelBindingOnProtocol(products::ProductId::kAnthropic, products::Protocol::kMessages,
                             "https://x.example/v1", "test-key");
  const llm::FieldCapture capture = llm::CaptureFields(messages, *mock, "pong", std::nullopt);
  REQUIRE(capture.Succeeded());
  REQUIRE(mock->last_url == "https://x.example/v1/messages");
  REQUIRE(HasHeader(mock->last_headers, "x-api-key: test-key"));
  REQUIRE(HasHeader(mock->last_headers, "anthropic-version: 2023-06-01"));
  REQUIRE_FALSE(HasHeader(mock->last_headers, "Authorization: Bearer test-key"));

  const products::ListingReport listing = products::ProbeListing(messages, *mock);
  REQUIRE(listing.Succeeded());
  REQUIRE(mock->last_url == "https://x.example/v1/models");
  REQUIRE(HasHeader(mock->last_headers, "x-api-key: test-key"));
  REQUIRE(HasHeader(mock->last_headers, "anthropic-version: 2023-06-01"));
  REQUIRE_FALSE(HasHeader(mock->last_headers, "Authorization: Bearer test-key"));
}

TEST_CASE("[probe] a probe body is what its own protocol sends", "[probe]") {
  auto probe = [](products::ProductId type, const std::string& address,
                  products::Protocol protocol) {
    auto [http, mock] = MakeMockHttpClient();
    mock->simulate_response = [](const std::string&, const std::string&,
                                 const std::vector<std::string>&, std::function<size_t(char*, size_t)> cb) {
      std::string frame = "data: [DONE]\n\n";
      cb(frame.data(), frame.size());
    };
    products::ModelBinding endpoint = ModelBindingOfType(type, address);
    endpoint.product = type;
    endpoint.protocol = protocol;
    llm::CaptureFields(endpoint, *mock, "pong", std::nullopt);
    return boost::json::parse(mock->last_body).as_object();
  };
  const boost::json::object openai =
      probe(products::ProductId::kOpenAI, "https://x.example/v1", products::Protocol::kChatCompletions);
  REQUIRE(openai.at("messages").as_array().size() == 1);
  REQUIRE(openai.at("messages").as_array()[0].as_object().at("content") == "pong");
  REQUIRE(openai.contains("stream_options"));
  REQUIRE_FALSE(openai.contains("max_tokens"));

  const boost::json::object anthropic =
      probe(products::ProductId::kAnthropic, "https://x.example", products::Protocol::kMessages);
  REQUIRE(anthropic.at("max_tokens").as_int64() > 0);
  REQUIRE_FALSE(anthropic.contains("stream_options"));

  const boost::json::object responses =
      probe(products::ProductId::kOpenAI, "https://x.example/v1", products::Protocol::kResponses);
  REQUIRE(responses.at("input").as_array()[0].as_object().at("type") == "message");
  REQUIRE(responses.at("input").as_array()[0].as_object().at("content").as_array()[0]
              .as_object().at("type") == "input_text");
  REQUIRE_FALSE(responses.contains("messages"));

  const boost::json::object ollama =
      probe(products::ProductId::kOllama, "http://localhost:11434", products::Protocol::kOllamaNative);
  REQUIRE(ollama.at("model") == "the-active-model");
  REQUIRE_FALSE(ollama.contains("stream_options"));
}
