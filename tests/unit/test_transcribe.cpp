// SPDX-License-Identifier: GPL-3.0-only

#include <functional>
#include "pu/core/http_client.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/transcribe.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/products/product.hpp"
#include "pu/config/agents.hpp"

#include <algorithm>
#include <cstring>
#include <string>

#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include "tests/mocks/mock_http_client.hpp"

using namespace pu;

namespace {

products::ModelBinding LlamaCppEndpoint() {
  products::ModelBinding cfg;
  cfg.product = products::ProductId::kLlamaCpp;
  cfg.protocol = products::Protocol::kChatCompletions;
  cfg.address = "http://127.0.0.1:9931/v1";
  cfg.model = "voxtral";
  return cfg;
}

void AnswerWith(tests::MockHttpClient* mock, const std::string& reply) {
  mock->simulate_response = [reply](const std::string&, const std::string&,
                                    const std::vector<std::string>&, std::function<size_t(char*, size_t)> write) {
    std::vector<char> buffer(reply.begin(), reply.end());
    write(buffer.data(), buffer.size());
  };
}

}  // namespace

TEST_CASE("A product that transcribes names the route it does", "[transcribe]") {
  CHECK(products::ProductTranscriptionPath(products::ProductId::kLlamaCpp) == "/audio/transcriptions");
}

TEST_CASE("A product that does not transcribe names no route", "[transcribe]") {
  for (const products::ProductId id : {products::ProductId::kOllama, products::ProductId::kAnthropic,
                                    products::ProductId::kOpenAI}) {
    INFO("product " << static_cast<int>(id));
    CHECK(products::ProductTranscriptionPath(id).empty());
  }
}

TEST_CASE("Transcribe refuses without sending when the product has no route", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  products::ModelBinding cfg = LlamaCppEndpoint();
  cfg.product = products::ProductId::kAnthropic;

  CHECK_THROWS_AS(llm::Transcribe(cfg, {}, *mock, "RIFF....", "audio/wav"),
                  std::system_error);
  CHECK(seen->last_url.empty());
}

TEST_CASE("Transcribe says nothing for nothing", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  const std::string transcript = llm::Transcribe(LlamaCppEndpoint(), {}, *mock, "", "audio/wav");

  CHECK(transcript.empty());
  CHECK(seen->last_url.empty());
}

TEST_CASE("Transcribe posts the audio as a multipart upload", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"type":"transcript.text.done","text":"hello there","usage":{"input_tokens":3,"output_tokens":2}})");

  const std::string transcript =
      llm::Transcribe(LlamaCppEndpoint(), {}, *mock, std::string("RIFF....WAVEfmt "), "audio/wav");

  CHECK(transcript == "hello there");
  CHECK(seen->last_url == "http://127.0.0.1:9931/v1/audio/transcriptions");
  CHECK(seen->last_method == pu::http::HttpMethod::kPost);

  bool multipart_named = false;
  for (const std::string& header : seen->last_headers) {
    if (header.find("multipart/form-data") != std::string::npos) multipart_named = true;
  }
  CHECK(multipart_named);

  CHECK(seen->last_body.find("name=\"file\"") != std::string::npos);
  CHECK(seen->last_body.find("filename=\"audio.wav\"") != std::string::npos);
  CHECK(seen->last_body.find("Content-Type: audio/wav") != std::string::npos);
  CHECK(seen->last_body.find("RIFF....WAVEfmt ") != std::string::npos);
  CHECK(seen->last_body.find("name=\"model\"") != std::string::npos);
  CHECK(seen->last_body.find("voxtral") != std::string::npos);
}

TEST_CASE("Transcribe sends the language when one is given", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"text":"bonjour"})");

  CHECK(llm::Transcribe(LlamaCppEndpoint(), {}, *mock, "RIFF", "audio/wav", "fr") == "bonjour");
  CHECK(seen->last_body.find("name=\"language\"") != std::string::npos);
  CHECK(seen->last_body.find("\r\nfr\r\n") != std::string::npos);
}

TEST_CASE("Transcribe reads a plain text answer too", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"transcript":"namaste"})");

  CHECK(llm::Transcribe(LlamaCppEndpoint(), {}, *mock, "RIFF", "audio/wav") == "namaste");
}

TEST_CASE("Transcribe trims the words it got", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"text":"  padded  \n"})");

  CHECK(llm::Transcribe(LlamaCppEndpoint(), {}, *mock, "RIFF", "audio/wav") == "padded");
}

TEST_CASE("Transcribe reports a server that has no audio model as a refusal", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  seen->simulated_status = 501;
  AnswerWith(seen,
             R"({"error":{"code":501,"message":"The current model does not support audio input."}})");

  CHECK_THROWS_AS(llm::Transcribe(LlamaCppEndpoint(), {}, *mock, "RIFF", "audio/wav"),
                  std::system_error);
}

TEST_CASE("Transcribe reports a bad upload as a refusal", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  seen->simulated_status = 400;
  AnswerWith(seen, R"({"error":{"message":"invalid audio format"}})");

  CHECK_THROWS_AS(llm::Transcribe(LlamaCppEndpoint(), {}, *mock, "RIFF", "audio/wav"),
                  std::system_error);
}

TEST_CASE("An unknown media type still gets an extension the server can guess", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"text":"ok"})");

  CHECK(llm::Transcribe(LlamaCppEndpoint(), {}, *mock, "ID3", "audio/mpeg") == "ok");
  CHECK(seen->last_body.find("filename=\"audio.mp3\"") != std::string::npos);
}

TEST_CASE("An endpoint that names a dictation address is dialled there", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"text":"bonjour"})");

  products::ModelBinding cfg = LlamaCppEndpoint();
  cfg.product = products::ProductId::kWorkBuddy;  // A cloud row with no route of its own.
  cfg.address = "https://copilot.tencent.com/v2";
  cfg.model = "deepseek-v4.1-flash";
  config::TranscriptionConfig voice;
  voice.address = "http://localhost:8099";
  voice.path = "/v1/audio/transcriptions";
  voice.model = "whisper-1";

  CHECK(llm::Transcribe(cfg, voice, *mock, "RIFF", "audio/wav") == "bonjour");
  CHECK(seen->last_url == "http://localhost:8099/v1/audio/transcriptions");
  CHECK(seen->last_body.find("whisper-1") != std::string::npos);
  CHECK(seen->last_body.find("deepseek-v4.1-flash") == std::string::npos);
}

TEST_CASE("A named dictation address without a path is not the chat row's path", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  products::ModelBinding cfg = LlamaCppEndpoint();
  cfg.product = products::ProductId::kWorkBuddy;
  config::TranscriptionConfig voice;
  voice.address = "http://localhost:8099";

  CHECK_THROWS_AS(llm::Transcribe(cfg, voice, *mock, "RIFF", "audio/wav"), std::system_error);
  CHECK(seen->last_url.empty());
}

TEST_CASE("A named dictation key signs the upload", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"text":"ok"})");

  products::ModelBinding cfg = LlamaCppEndpoint();
  cfg.api_key = "chat-key";
  config::TranscriptionConfig voice;
  voice.address = "http://localhost:8099";
  voice.path = "/v1/audio/transcriptions";
  voice.api_key = "audio-key";

  CHECK(llm::Transcribe(cfg, voice, *mock, "RIFF", "audio/wav") == "ok");
  bool audio_key = false;
  bool chat_key = false;
  for (const std::string& header : seen->last_headers) {
    if (header == "Authorization: Bearer audio-key") audio_key = true;
    if (header.find("chat-key") != std::string::npos) chat_key = true;
  }
  CHECK(audio_key);
  CHECK_FALSE(chat_key);
}
