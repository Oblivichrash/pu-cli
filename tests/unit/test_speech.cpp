// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "pu/core/http_client.hpp"
#include "pu/core/provider_error.hpp"
#include "pu/llm/speech.hpp"
#include "pu/products/model_binding.hpp"

#include <string>
#include <system_error>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "tests/mocks/mock_http_client.hpp"

using namespace pu;

namespace {

products::ModelBinding OmniEndpoint() {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kWorkBuddy;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = "http://127.0.0.1:8492/v1";
  cfg.model = "LFM3-Omni-2B";
  return cfg;
}

void AnswerWith(tests::MockHttpClient* mock, unsigned status, const std::string& reply) {
  mock->simulated_status = status;
  mock->simulate_response = [reply](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> write) {
    std::vector<char> buffer(reply.begin(), reply.end());
    write(buffer.data(), buffer.size());
  };
}

}  // namespace

TEST_CASE("Speak posts the OpenAI speech shape to the endpoint's own host", "[speech]") {
  auto [mock, raw] = tests::MakeMockHttpClient();
  AnswerWith(raw, 200, "RIFF----WAVE");

  const products::ModelBinding cfg = OmniEndpoint();
  const std::string wav = llm::Speak(cfg, *mock, "hello");

  CHECK(wav == "RIFF----WAVE");
  CHECK(raw->last_url == "http://127.0.0.1:8492/v1/audio/speech");
  CHECK(raw->last_body.find("\"model\":\"LFM3-Omni-2B\"") != std::string::npos);
  CHECK(raw->last_body.find("\"input\":\"hello\"") != std::string::npos);
  CHECK(raw->last_body.find("voice") == std::string::npos);
}

TEST_CASE("A speech voice and a dedicated address travel on the request", "[speech]") {
  auto [mock, raw] = tests::MakeMockHttpClient();
  AnswerWith(raw, 200, "RIFF----WAVE");

  products::ModelBinding cfg = OmniEndpoint();
  cfg.speech_address = "http://127.0.0.1:8493/v1";
  cfg.speech_voice = "male";
  llm::Speak(cfg, *mock, "hello");

  CHECK(raw->last_url == "http://127.0.0.1:8493/v1/audio/speech");
  CHECK(raw->last_body.find("\"voice\":\"male\"") != std::string::npos);
}

TEST_CASE("An empty text asks for nothing", "[speech]") {
  auto [mock, raw] = tests::MakeMockHttpClient();
  AnswerWith(raw, 200, "RIFF----WAVE");

  CHECK(llm::Speak(OmniEndpoint(), *mock, "") .empty());
  CHECK(raw->last_body.empty());
}

TEST_CASE("A server without speech answers 501 and the words are the server's", "[speech]") {
  auto [mock, raw] = tests::MakeMockHttpClient();
  AnswerWith(raw, 501, "no audio model here");

  try {
    llm::Speak(OmniEndpoint(), *mock, "hello");
    FAIL("expected a throw");
  } catch (const std::system_error& e) {
    CHECK(e.code() == core::provider_errc::not_supported);
    CHECK(std::string(e.what()).find("no audio model here") != std::string::npos);
  }
}
