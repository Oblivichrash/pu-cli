// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_vector.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "pu/model/endpoint.hpp"
#include "pu/llm/field_capture.hpp"
#include "tests/mocks/mock_http_client.hpp"
#include "tests/mocks/test_helpers.hpp"

using namespace pu;
using namespace pu::tests;

namespace {

// An OpenAI-format stream whose usage frame arrives split over two `data:` lines, so the
// summary can only be right if the join the reader itself does is repeated here.
const char* kOpenAIStream =
    "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"content\":\"pong\","
    "\"reasoning_content\":\"thinking\"},\"finish_reason\":null}]}\n"
    "\n"
    // One usage payload split over two `data:` lines, the way a vendor that flushes
    // mid-object sends it: the fragments join, and the summary reads the joined frame.
    "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":3,\"prompt_tokens_details\":"
    "{\"cached_tokens\":2},\"comp"
    "data: letion_tokens\":1,\"total_tokens\":4,\"credit\":9}}\n"
    "\n"
    "data: [DONE]\n";

const char* kOllamaStream =
    "{\"model\":\"the-model\",\"message\":{\"role\":\"assistant\",\"content\":\"pong\"}}\n";

}  // namespace

TEST_CASE("[probe] an openai stream names its fields at each level", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, pu::http::WriteCallback cb) {
    const std::string raw = kOpenAIStream;
    std::string copy = raw; cb(copy.data(), copy.size());
  };

  const llm::FieldCapture report =
      llm::CaptureFields(EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock,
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
                               const std::vector<std::string>&, pu::http::WriteCallback cb) {
    const std::string raw = kOllamaStream;
    std::string copy = raw; cb(copy.data(), copy.size());
  };

  const llm::FieldCapture report =
      llm::CaptureFields(EndpointOfType(model::VendorId::kOllama, "http://localhost:11434"), *mock,
                       "Say the single word: pong", std::nullopt);

  REQUIRE(mock->last_url == "http://localhost:11434/api/chat");
  REQUIRE(report.frames == 1);
  REQUIRE(report.keys.at("message").count("content") == 1);
}

TEST_CASE("[probe] a stream no frame of which parses says so", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, pu::http::WriteCallback cb) {
    const std::string raw = "<html>vendor error</html>\n";
    std::string copy = raw; cb(copy.data(), copy.size());
  };

  const llm::FieldCapture report =
      llm::CaptureFields(EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock,
                       "Say the single word: pong", std::nullopt);

  REQUIRE_FALSE(report.stream_parsed);
  REQUIRE(report.frames == 0);
  // The code and the byte count are what tell "the vendor answered a page" apart from
  // "the vendor answered a stream whose shape changed", which is the whole point of a
  // capture run.
  REQUIRE(report.http_status == 200);
  REQUIRE(report.bytes == std::string("<html>vendor error</html>\n").size());
  REQUIRE(report.error == "no frame of " + std::to_string(report.bytes) + " bytes parsed");

  const std::string text = llm::FormatFieldCapture(report);
  REQUIRE(text.find("http 200") != std::string::npos);
  REQUIRE(text.find("bytes parsed") != std::string::npos);
}

TEST_CASE("[probe] an empty answer says the vendor sent nothing", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, pu::http::WriteCallback) {};

  const llm::FieldCapture report =
      llm::CaptureFields(EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock,
                       "Say the single word: pong", std::nullopt);

  REQUIRE(report.http_status == 200);
  REQUIRE(report.bytes == 0);
  REQUIRE(report.error == "the vendor answered no bytes");
}

TEST_CASE("[probe] the raw stream lands where --out names", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, pu::http::WriteCallback cb) {
    const std::string raw = kOpenAIStream;
    std::string copy = raw; cb(copy.data(), copy.size());
  };

  const auto path = std::filesystem::temp_directory_path() / "pu_probe_test.raw";
  std::filesystem::remove(path);

  llm::CaptureFields(EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock,
                   "Say the single word: pong", path.string());

  REQUIRE(std::filesystem::file_size(path) == std::string(kOpenAIStream).size());
  std::filesystem::remove(path);
}

TEST_CASE("[probe] a listing is walked the way its shape reads it", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{
        200, R"({"object":"list","data":[
          {"id":"m-one","owned_by":"vendor","context_window":4096,"effort":{"default_level":"high"}},
          {"id":"m-two","owned_by":"vendor"}
        ]})"};
  };

  const llm::ListingReport report = llm::ProbeListing(
      EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE(report.parsed);
  REQUIRE(report.http_status == 200);
  REQUIRE(report.entries == 2);
  REQUIRE(report.url == "https://x.example/v1/models");
  REQUIRE(report.keys.at("top-level").count("data") == 1);
  // Both entries are walked: a field one of them carries is a field this vendor sends.
  REQUIRE(report.keys.at("entry").count("context_window") == 1);
  REQUIRE(report.keys.at("entry.effort").count("default_level") == 1);
}

TEST_CASE("[probe] a listing is asked for the names its shape reads", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[{"id":"m"}]})"};
  };

  const llm::ListingReport report = llm::ProbeListing(
      EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock);

  // The OpenAI shape names no capability field, so nothing is reported absent: a shape that
  // does not ask is not a vendor that dropped anything.
  REQUIRE(report.shape_fields_absent.empty());
}

TEST_CASE("[probe] a listing that is not JSON says so rather than reporting an empty shape",
          "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, "<html>not json</html>"};
  };

  const llm::ListingReport report = llm::ProbeListing(
      EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE_FALSE(report.parsed);
  REQUIRE(report.error.find("does not parse as JSON") != std::string::npos);
  REQUIRE(report.shape_fields_absent.empty());
}

TEST_CASE("[probe] both report types answer success by whether the answer parsed", "[probe]") {
  // The two shapes differ — one describes a stream, the other an object — but the question a
  // probe's exit code asks is the same, so it is asked of the report rather than spelled out
  // at each call site where the two could drift apart.
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, pu::http::WriteCallback cb) {
    const std::string frame =
        "data: {\"choices\":[{\"delta\":{\"text\":\"hi\"},\"stop_reason\":\"stop\"}]}\n\n"
        "data: [DONE]\n\n";
    cb(const_cast<char*>(frame.data()), frame.size());
  };
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, R"({"data":[{"id":"m"}]})"};
  };

  const llm::FieldCapture capture = llm::CaptureFields(
      EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock, "hi",
      std::nullopt);
  const llm::ListingReport listing =
      llm::ProbeListing(EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE(capture.stream_parsed);
  REQUIRE(capture.Succeeded());
  REQUIRE(listing.parsed);
  REQUIRE(listing.Succeeded());
}

TEST_CASE("[probe] a report of nothing that parsed is a failure on both paths", "[probe]") {
  auto [http, mock] = MakeMockHttpClient();
  mock->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&, pu::http::WriteCallback cb) {
    const std::string raw = "<html>vendor error</html>\n";
    std::string copy = raw; cb(copy.data(), copy.size());
  };
  mock->simulate_get = [](const std::string&, const std::vector<std::string>&) {
    return pu::http::Response{200, "not json either"};
  };

  const llm::FieldCapture capture = llm::CaptureFields(
      EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock, "hi",
      std::nullopt);
  const llm::ListingReport listing =
      llm::ProbeListing(EndpointOfType(model::VendorId::kOpenAI, "https://x.example/v1"), *mock);

  REQUIRE_FALSE(capture.Succeeded());
  REQUIRE_FALSE(listing.Succeeded());
}

TEST_CASE("[probe] a probe body is what its own protocol sends", "[probe]") {
  // A probe has no provider to ask for a request, and a body it hard-codes is a second copy of
  // the vendor row. The copy that mattered was the one missing: three protocols answered a body
  // shaped for a fourth, so the probe reported a refusal the product never gave.
  auto probe = [](model::VendorId type, const std::string& address,
                  model::Protocol protocol) {
    auto [http, mock] = MakeMockHttpClient();
    mock->simulate_response = [](const std::string&, const std::string&,
                                 const std::vector<std::string>&, pu::http::WriteCallback cb) {
      std::string frame = "data: [DONE]\n\n";
      cb(frame.data(), frame.size());
    };
    model::Endpoint endpoint = EndpointOfType(type, address);
    endpoint.vendor = type;
    endpoint.protocol = protocol;
    llm::CaptureFields(endpoint, *mock, "pong", std::nullopt);
    return boost::json::parse(mock->last_body).as_object();
  };
  const boost::json::object openai =
      probe(model::VendorId::kOpenAI, "https://x.example/v1", model::Protocol::kChatCompletions);
  REQUIRE(openai.at("messages").as_array().size() == 1);
  REQUIRE(openai.at("messages").as_array()[0].as_object().at("content") == "pong");
  REQUIRE(openai.contains("stream_options"));
  REQUIRE_FALSE(openai.contains("max_tokens"));

  // The cap is required on this protocol, so a probe that left it out would measure the 400 rather
  // than the model.
  const boost::json::object anthropic =
      probe(model::VendorId::kAnthropic, "https://x.example", model::Protocol::kMessages);
  REQUIRE(anthropic.at("max_tokens").as_int64() > 0);
  REQUIRE_FALSE(anthropic.contains("stream_options"));

  // A Responses turn is a list of items, and the system prompt is a field rather than an item.
  const boost::json::object responses =
      probe(model::VendorId::kOpenAI, "https://x.example/v1", model::Protocol::kResponses);
  REQUIRE(responses.at("input").as_array()[0].as_object().at("type") == "message");
  REQUIRE(responses.at("input").as_array()[0].as_object().at("content").as_array()[0]
              .as_object().at("type") == "input_text");
  REQUIRE_FALSE(responses.contains("messages"));

  // Ollama takes no stream options and names the model like the rest.
  const boost::json::object ollama =
      probe(model::VendorId::kOllama, "http://localhost:11434", model::Protocol::kOllamaNative);
  REQUIRE(ollama.at("model") == "the-active-model");
  REQUIRE_FALSE(ollama.contains("stream_options"));
}
