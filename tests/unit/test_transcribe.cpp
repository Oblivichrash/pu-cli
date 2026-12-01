// SPDX-License-Identifier: GPL-3.0-only
// What `Transcribe` promises, checked against a model server that is not there.
//
// The protocol is the whole of the contract: llama.cpp takes a multipart upload, answers a JSON
// object with the transcript in it, and refuses with 501 when no audio projector is loaded. None
// of that can be discovered from this machine, so the test pins it here instead -- the shapes are
// taken from llama.cpp's own `test_compat_oai_transcription.py`, which is the authority on the
// endpoint rather than its undocumented README.

#include "pu/core/http_client.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/model/backend.hpp"
#include "pu/model/gateway.hpp"

#include <algorithm>
#include <cstring>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "mocks/mock_http_client.hpp"

using namespace pu;

namespace {

model::Backend LlamaCppBackend() {
  model::Backend cfg;
  cfg.gateway = model::GatewayId::kLlamaCpp;
  cfg.host = "http://localhost:8080/v1";
  cfg.model = "voxtral";
  return cfg;
}

// A model server that answers `reply` to whatever it is asked.
//
// The write callback is handed a buffer to fill rather than a sink to print into, which is the
// shape its type states: it copies the reply into the caller's bytes and reports what it used.
void AnswerWith(tests::MockHttpClient* mock, const std::string& reply) {
  mock->simulate_response = [reply](const std::string&, const std::string&,
                                    const std::vector<std::string>&, pu::http::WriteCallback write) {
    std::vector<char> buffer(reply.begin(), reply.end());
    write(buffer.data(), buffer.size());
  };
}

}  // namespace

TEST_CASE("A gateway that transcribes names the route it does", "[transcribe]") {
  CHECK(model::GatewayTranscriptionPath(model::GatewayId::kLlamaCpp) == "/audio/transcriptions");
}

TEST_CASE("A gateway that does not transcribe names no route", "[transcribe]") {
  // Asked of the table rather than of a gateway the caller recognises by name: which products
  // transcribe is one fact with one home, and a caller that restated it would be a second copy.
  for (const model::GatewayId id : {model::GatewayId::kOllama, model::GatewayId::kAnthropic,
                                    model::GatewayId::kOpenAI}) {
    INFO("gateway " << static_cast<int>(id));
    CHECK(model::GatewayTranscriptionPath(id).empty());
  }
}

TEST_CASE("Transcribe refuses without sending when the gateway has no route", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  model::Backend cfg = LlamaCppBackend();
  cfg.gateway = model::GatewayId::kAnthropic;

  CHECK_THROWS_AS(llm::Transcribe(cfg, *mock, "RIFF....", "audio/wav"),
                  llm::TranscriptionUnavailable);
  // The socket was never touched: the answer was in the table, so there was nothing to ask.
  CHECK(seen->last_url.empty());
}

TEST_CASE("Transcribe says nothing for nothing", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  const std::string transcript = llm::Transcribe(LlamaCppBackend(), *mock, "", "audio/wav");

  CHECK(transcript.empty());
  // No audio is no request: a round trip to learn that silence is silent is a round trip wasted.
  CHECK(seen->last_url.empty());
}

TEST_CASE("Transcribe posts the audio as a multipart upload", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"type":"transcript.text.done","text":"hello there","usage":{"input_tokens":3,"output_tokens":2}})");

  const std::string transcript =
      llm::Transcribe(LlamaCppBackend(), *mock, std::string("RIFF....WAVEfmt "), "audio/wav");

  CHECK(transcript == "hello there");
  CHECK(seen->last_url == "http://localhost:8080/v1/audio/transcriptions");
  CHECK(seen->last_method == pu::http::HttpMethod::kPost);

  bool multipart_named = false;
  for (const std::string& header : seen->last_headers) {
    if (header.find("multipart/form-data") != std::string::npos) multipart_named = true;
  }
  CHECK(multipart_named);

  // The boundary is fixed rather than random so the body is assertable, and the file part is
  // named `file` because that is the field llama.cpp reads; a part under another name is a 400.
  CHECK(seen->last_body.find("name=\"file\"") != std::string::npos);
  // The extension comes from the media type, because llama.cpp guesses the container from it and
  // a `.bin` holding a wave file is refused.
  CHECK(seen->last_body.find("filename=\"audio.wav\"") != std::string::npos);
  CHECK(seen->last_body.find("Content-Type: audio/wav") != std::string::npos);
  CHECK(seen->last_body.find("RIFF....WAVEfmt ") != std::string::npos);
  CHECK(seen->last_body.find("name=\"model\"") != std::string::npos);
  CHECK(seen->last_body.find("voxtral") != std::string::npos);
}

TEST_CASE("Transcribe sends the language when one is given", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"text":"bonjour"})");

  CHECK(llm::Transcribe(LlamaCppBackend(), *mock, "RIFF", "audio/wav", "fr") == "bonjour");
  CHECK(seen->last_body.find("name=\"language\"") != std::string::npos);
  CHECK(seen->last_body.find("\r\nfr\r\n") != std::string::npos);
}

TEST_CASE("Transcribe reads a plain text answer too", "[transcribe]") {
  // The bare object is the shape an answer takes when the server is asked not to stream.
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"transcript":"namaste"})");

  CHECK(llm::Transcribe(LlamaCppBackend(), *mock, "RIFF", "audio/wav") == "namaste");
}

TEST_CASE("Transcribe trims the words it got", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"text":"  padded  \n"})");

  // The field is typed into, and a leading newline in it would be a paragraph nobody dictated.
  CHECK(llm::Transcribe(LlamaCppBackend(), *mock, "RIFF", "audio/wav") == "padded");
}

TEST_CASE("Transcribe reports a server that has no audio model as a refusal", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  seen->simulated_status = 501;
  AnswerWith(seen,
             R"({"error":{"code":501,"message":"The current model does not support audio input."}})");

  // Refused rather than unavailable: the route is there and the model behind it cannot hear. The
  // difference is what the page acts on -- it drops the button either way, but the sentence it
  // shows the reader is the server's own.
  CHECK_THROWS_AS(llm::Transcribe(LlamaCppBackend(), *mock, "RIFF", "audio/wav"),
                  llm::TranscriptionRefused);
}

TEST_CASE("Transcribe reports a bad upload as a refusal", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  seen->simulated_status = 400;
  AnswerWith(seen, R"({"error":{"message":"invalid audio format"}})");

  CHECK_THROWS_AS(llm::Transcribe(LlamaCppBackend(), *mock, "RIFF", "audio/wav"),
                  llm::TranscriptionRefused);
}

TEST_CASE("An unknown media type still gets an extension the server can guess", "[transcribe]") {
  const auto [mock, seen] = tests::MakeMockHttpClient();
  AnswerWith(seen, R"({"text":"ok"})");

  CHECK(llm::Transcribe(LlamaCppBackend(), *mock, "ID3", "audio/mpeg") == "ok");
  CHECK(seen->last_body.find("filename=\"audio.mp3\"") != std::string::npos);
}
