// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "serve/serve_internal.hpp"
#include "cli/cli.hpp"
#include "config/agent_setup.hpp"
#include "pu/products/product.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/core/platform.hpp"
#include "pu/session/session.hpp"
#include "tests/mocks/serve_harness.hpp"
#include "tests/mocks/test_helpers.hpp"

#include <boost/json.hpp>
#include <spdlog/spdlog.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace fs = std::filesystem;

using pu::tests::Append;
using pu::tests::HttpResponse;
using pu::tests::ScopedEnvVar;
using pu::tests::ServeHarness;
using pu::tests::TestHttpClient;

namespace {

// The words a malformed body answers with: the parser's own, read from the same input.
std::string JsonParserWords(const std::string& text) {
  try {
    boost::json::parse(text);
  } catch (const boost::system::system_error& e) {
    return e.what();
  }
  return "";
}

pu::OutputBlock ToolBlock(const std::string& id, const std::string& name,
                          boost::json::value arguments) {
  pu::ToolCall call;
  call.id = id;
  call.name = name;
  call.arguments = std::move(arguments);
  return pu::OutputBlock{pu::OutputBlock::Kind::kTool, {}, {}, call,
                         pu::OutputToolStatus::kPending};
}

// Read the whole file and return its contents. The stream is scoped inside
// this helper, so its handle is always released before the caller touches the
// file again (e.g. fs::remove or an HTTP request that replaces the file).
std::string ReadFileText(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  REQUIRE(file.is_open());
  return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

}  // namespace

namespace {

boost::json::value ParseJson(const std::string& s) { return boost::json::parse(s); }

// A failure reads as what was said, then what its code means, so a caller checking the words
// looks at the front of the string.
bool StartsWith(const boost::json::value& said, std::string_view opening) {
  const std::string text = boost::json::value_to<std::string>(said);
  return text.starts_with(opening);
}

boost::json::value HistoryOf(TestHttpClient& client) {
  return ParseJson(client.Get("/api/history")).at("messages");
}

class BesideTheExecutable {
 public:
  explicit BesideTheExecutable(const fs::path& dir) : dir_(dir) {
    std::error_code ec;
    fs::create_directories(dir_, ec);
    failed_ = static_cast<bool>(ec);
  }
  ~BesideTheExecutable() {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }
  BesideTheExecutable(const BesideTheExecutable&) = delete;
  BesideTheExecutable& operator=(const BesideTheExecutable&) = delete;
  bool failed() const { return failed_; }

 private:
  fs::path dir_;
  bool failed_ = false;
};

}  // namespace

TEST_CASE("serve API /api/session", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  std::string body = client.Get("/api/session");
  auto j = ParseJson(body);

  REQUIRE(j.at("success") == true);
  REQUIRE(j.at("agent_name") == "chat");
  REQUIRE(j.at("product") == "ollama");
  REQUIRE(j.at("model_binding_model") == "test-model");
  REQUIRE(j.as_object().if_contains("model_binding_address") != nullptr);
  REQUIRE_FALSE(boost::json::value_to<std::string>(j.at("model_binding_address")).empty());
}

TEST_CASE("serve API /api/session says how much context the model holds", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto j = ParseJson(client.Get("/api/session"));

  REQUIRE(j.as_object().contains("context_window"));
  CHECK(j.at("context_window") == 8192);
}

TEST_CASE("serve API /api/session names the endpoint it is talking to", "[serve][api]") {
  ServeHarness harness("workbuddy");
  auto client = harness.Client();

  auto j = ParseJson(client.Get("/api/session"));

  REQUIRE(j.at("success") == true);
  REQUIRE(j.at("product") == "workbuddy");
  REQUIRE(j.at("model_binding_model") == "test-model");
}

TEST_CASE("serve API /api/transcribe names an endpoint that cannot listen", "[serve][api]") {
  ServeHarness harness;  // ollama: its row carries no transcription path.
  auto client = harness.Client();

  const auto res = client.PostFile("/api/transcribe", std::string(44, '\0'), "audio/wav");

  CHECK(res.status == 501);
  CHECK(res.body.find("no transcription route") != std::string::npos);
}

TEST_CASE("serve API /api/rewind steps back a turn the page asked", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  Append(session->Messages(), "user", "first");
  Append(session->Messages(), "assistant", "second");
  Append(session->Messages(), "user", "mine");

  const auto j = HistoryOf(client);
  REQUIRE(j.as_array().size() == 3);

  const auto rewind = client.PostFull("/api/rewind", boost::json::object{{"turn", 3}});
  CHECK(rewind.status == 200);
}

TEST_CASE("serve API /api/history initially empty", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto j = HistoryOf(client);

  REQUIRE(j.is_array());
  REQUIRE(j.as_array().empty());
}

TEST_CASE("serve API /api/history says how each tool call ended", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  pu::Conversation& conversation = session->Messages();
  Append(conversation, "user", "run it");

  pu::ChatMessage assistant;
  assistant.role = "assistant";
  assistant.output_blocks.push_back(ToolBlock(
      "call_1", "execute_bash", boost::json::object{{"command", "echo hi"}}));
  assistant.output_blocks.push_back(ToolBlock(
      "call_2", "execute_bash", boost::json::object{{"command", "echo there"}}));
  conversation.Append(assistant);

  pu::ChatMessage receipt;
  receipt.role = "tool";
  receipt.tool_call_id = "call_1";
  receipt.tool_name = "execute_bash";
  receipt.SetText(boost::json::serialize(boost::json::object{
      {"success", true}, {"blocked", false}, {"output", "hi\n"}, {"error", ""}, {"exit_code", 0}}));
  conversation.Append(receipt);

  auto j = HistoryOf(client);
  REQUIRE(j.as_array().size() == 3);

  const boost::json::value& call_turn = j.as_array()[1];
  const boost::json::array& blocks = call_turn.at("output_blocks").as_array();
  REQUIRE(blocks.size() == 2);
  REQUIRE(blocks[0].at("status") == "completed");
  REQUIRE(blocks[1].at("status") == "pending");
  REQUIRE_FALSE(call_turn.as_object().contains("tool_calls"));
  REQUIRE_FALSE(call_turn.as_object().contains("tool_call_status"));

  const boost::json::value& result_turn = j.as_array()[2];
  REQUIRE(result_turn.at("output") == "hi\n");
  REQUIRE(result_turn.at("error") == "");
}

TEST_CASE("serve API /api/history names a call the turn never ran", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  pu::Conversation& conversation = session->Messages();
  Append(conversation, "user", "run it");

  pu::ChatMessage assistant;
  assistant.role = "assistant";
  assistant.output_blocks.push_back(ToolBlock(
      "call_1", "execute_bash", boost::json::object{{"command", "echo hi"}}));
  conversation.Append(assistant);

  conversation.SealInterruptedToolCalls();

  auto j = HistoryOf(client);
  REQUIRE(j.as_array().size() == 3);
  const boost::json::array& blocks = j.as_array()[1].at("output_blocks").as_array();
  REQUIRE(blocks.size() == 1);
  REQUIRE(blocks[0].at("status") == "interrupted");
  REQUIRE(j.as_array()[2].at("role") == "tool");
}

TEST_CASE("serve API /api/history keeps a result it cannot parse", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  pu::Conversation& conversation = session->Messages();
  Append(conversation, "user", "run it");

  pu::ChatMessage assistant;
  assistant.role = "assistant";
  assistant.output_blocks.push_back(ToolBlock(
      "call_1", "execute_bash", boost::json::object{{"command", "ls"}}));
  conversation.Append(assistant);

  pu::ChatMessage receipt;
  receipt.role = "tool";
  receipt.tool_call_id = "call_1";
  receipt.tool_name = "execute_bash";
  receipt.SetText("plain text from a tool");
  conversation.Append(receipt);

  auto j = HistoryOf(client);
  REQUIRE(j.as_array().size() == 3);
  REQUIRE(j.as_array()[2].at("output") == "plain text from a tool");
  REQUIRE(j.as_array()[2].at("error") == "");
  REQUIRE_FALSE(j.as_array()[2].as_object().contains("page"));
}

TEST_CASE("serve API /api/history replays a page as a page", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  pu::Conversation& conversation = session->Messages();
  Append(conversation, "user", "show the log");

  pu::ChatMessage assistant;
  assistant.role = "assistant";
  assistant.output_blocks.push_back(ToolBlock(
      "call_1", "execute_bash", boost::json::object{{"command", "cat log"}}));
  conversation.Append(assistant);

  pu::ChatMessage receipt;
  receipt.role = "tool";
  receipt.tool_call_id = "call_1";
  receipt.tool_name = "execute_bash";
  const std::string page =
      R"({"success":true,"blocked":false,"output":"one\ntwo","error":"","exit_code":0,)"
      R"("lines":{"first":1,"last":2,"of":3500},)"
      R"("stored":{"printed":3500,"kept":80,"dropped":3420,"printed_bytes":200000,)"
      R"("kept_bytes":5000,"kept_from":"the end"},)"
      R"("buffer":{"id":"b1","source":"cat log","rank":0}})";
  receipt.SetText(page);
  conversation.Append(receipt);

  auto j = HistoryOf(client);
  const auto& turn = j.as_array()[2].as_object();
  REQUIRE(turn.at("output") == "one\ntwo");
  REQUIRE(turn.contains("page"));
  REQUIRE(turn.at("page").at("lines").at("of").as_int64() == 3500);
  REQUIRE(turn.at("page").at("stored").at("dropped").as_int64() == 3420);
}

TEST_CASE("serve API /api/model-binding says what is in force", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto j = ParseJson(client.Get("/api/model-binding")).at("model_binding");

  REQUIRE(j.at("product") == "ollama");
  REQUIRE(j.at("model") == "test-model");
  const auto& obj = j.as_object();
  REQUIRE(!obj.contains("products"));
  REQUIRE(!obj.contains("models"));
  REQUIRE(!obj.contains("model_error"));
  CHECK(obj.at("reasoning_effort") == "auto");
}

TEST_CASE("serve API /api/catalogue asks the configured address, not the product default", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto j = ParseJson(client.Get("/api/catalogue?product=ollama&protocol=ollama-native"));

  REQUIRE(j.at("error") == "");
  const auto& models = j.at("models");
  REQUIRE(models.as_array().size() == 2);
  REQUIRE(models.as_array()[0].at("id") == "test-model");
  REQUIRE(models.as_array()[1].at("id") == "second-model");
  REQUIRE(models.as_array()[0].at("capabilities").is_object());
}

namespace {
boost::json::value ModelBindingInFile(const fs::path& home) {
  std::ifstream file(home / ".pu" / "agents.json", std::ios::binary);
  REQUIRE(file.is_open());
  const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  INFO(text);
  const boost::json::value document = boost::json::parse(text);
  const boost::json::object& root = document.as_object();
  REQUIRE(root.contains("model_binding"));
  return root.at("model_binding");
}

}  // namespace

TEST_CASE("serve API /api/transcription is shared across model bindings", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto ollama = ParseJson(client.Get("/api/transcription"));
  CHECK(ollama.at("transcription").at("available") == false);

  const auto set = client.PostFull(
      "/api/transcription", boost::json::object{
                               {"address", "http://127.0.0.1:8099"},
                               {"path", "/v1/audio/transcriptions"},
                               {"model", "whisper-1"}});
  REQUIRE(set.status == 200);
  const auto body = ParseJson(set.body).at("transcription");
  CHECK(body.at("available") == true);
  CHECK(body.at("model") == "whisper-1");

  const std::string text = ReadFileText(harness.Home() / ".pu" / "agents.json");
  const boost::json::value& root = boost::json::parse(text);
  const boost::json::value& voice = root.at("transcription");
  CHECK(voice.at("address") == "http://127.0.0.1:8099");
  CHECK(voice.at("path") == "/v1/audio/transcriptions");
  CHECK(voice.at("model") == "whisper-1");

  const auto switched = client.PostFull(
      "/api/model-binding", boost::json::object{{"product", "openai"},
                      {"protocol", "chat-completions"},
                                                 {"model", "test-model"}});
  REQUIRE(switched.status == 200);
  const auto after_switch = ParseJson(client.Get("/api/transcription")).at("transcription");
  CHECK(after_switch.at("available") == true);
  CHECK(after_switch.at("model") == "whisper-1");

  const auto bad_path = client.PostFull(
      "/api/transcription", boost::json::object{{"path", "audio/transcriptions"}});
  CHECK(bad_path.status == 400);
  CHECK(StartsWith(ParseJson(bad_path.body).at("error"), "'path' must start with /"));

  const auto cleared = client.PostFull(
      "/api/transcription", boost::json::object{{"address", ""}, {"path", ""}, {"model", ""}});
  REQUIRE(cleared.status == 200);
  const auto cleared_body = ParseJson(cleared.body).at("transcription");
  CHECK(cleared_body.at("available") == false);
  const std::string cleared_text = ReadFileText(harness.Home() / ".pu" / "agents.json");
  CHECK(boost::json::parse(cleared_text).as_object().if_contains("transcription") == nullptr);
}

TEST_CASE("serve API /api/transcription keeps placeholders and rejects a failed file write",
          "[serve][api]") {
  ScopedEnvVar voice_host("PU_TEST_VOICE_HOST", "http://127.0.0.1:9931/v1");
  ScopedEnvVar audio_key("PU_TEST_AUDIO_KEY", "secret-audio-key");
  ServeHarness harness;
  auto client = harness.Client();
  const fs::path config = harness.Home() / ".pu" / "agents.json";

  {
    std::ifstream in(config, std::ios::binary);
    REQUIRE(in.is_open());
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    boost::json::object root = boost::json::parse(text).as_object();
    root["transcription"] = boost::json::object{
        {"address", "${PU_TEST_VOICE_HOST}"},
        {"path", "/audio/transcriptions"},
        {"api_key", "${PU_TEST_AUDIO_KEY}"},
    };
    const std::string serialized = boost::json::serialize(root);
    std::ofstream out(config, std::ios::binary | std::ios::trunc);
    out << serialized;
    out.close();
    REQUIRE(out.good());
    std::ifstream verify(config, std::ios::binary);
    const std::string verified((std::istreambuf_iterator<char>(verify)),
                               std::istreambuf_iterator<char>());
    CAPTURE(verified);
    REQUIRE(verified.find("${PU_TEST_VOICE_HOST}") != std::string::npos);
  }
  harness.Stop();
  harness.ReinitializeRuntime();
  {
    std::ifstream verify_after_reinit(config, std::ios::binary);
    const std::string text_after_reinit((std::istreambuf_iterator<char>(verify_after_reinit)),
                                        std::istreambuf_iterator<char>());
    CAPTURE(text_after_reinit);
    REQUIRE(text_after_reinit.find("${PU_TEST_VOICE_HOST}") != std::string::npos);
  }
  const int port = harness.Port();
  harness.ServerThread() = std::thread(
      [port, &harness] { pu::serve::RunServer(pu::tests::kServeHost, static_cast<std::uint16_t>(port), harness.RuntimeRef()); });
  REQUIRE(pu::tests::WaitForPort(pu::tests::kServeHost, port, 15000));

  const auto before = ParseJson(client.Get("/api/transcription")).at("transcription");
  CHECK(before.at("address") == "${PU_TEST_VOICE_HOST}");
  CHECK(before.at("path") == "/audio/transcriptions");
  CHECK(before.at("available") == true);

  const auto set = client.PostFull("/api/transcription", boost::json::object{
                                                             {"model", "whisper-1"}});
  REQUIRE(set.status == 200);
  const auto after = ParseJson(set.body).at("transcription");
  CHECK(after.at("address") == "${PU_TEST_VOICE_HOST}");
  CHECK(after.at("path") == "/audio/transcriptions");
  CHECK(after.at("model") == "whisper-1");

  const std::string text = ReadFileText(config);
  const boost::json::value root = boost::json::parse(text);
  const boost::json::object& voice = root.at("transcription").as_object();
  CHECK(voice.at("address") == "${PU_TEST_VOICE_HOST}");
  CHECK(voice.at("path") == "/audio/transcriptions");
  CHECK(voice.at("api_key") == "${PU_TEST_AUDIO_KEY}");
  CHECK(voice.at("model") == "whisper-1");
  CHECK(text.find("secret-audio-key") == std::string::npos);

#ifdef _WIN32
  // Hold a read-shared (no delete) handle so the subsequent replace fails,
  // but the file itself stays readable so we can verify it was not modified.
  HANDLE held = ::CreateFileW(config.wstring().c_str(), GENERIC_READ,
                              FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  REQUIRE(held != INVALID_HANDLE_VALUE);
#else
  std::error_code ec;
  fs::permissions(config.parent_path(), fs::perms::owner_read, ec);
  REQUIRE_FALSE(ec);
#endif
  const auto failed = client.PostFull("/api/transcription", boost::json::object{
                                                                {"model", "other"}});
#ifndef _WIN32
  fs::permissions(config.parent_path(), fs::perms::owner_read | fs::perms::owner_write |
                                            fs::perms::owner_exec, ec);
#endif
#ifdef _WIN32
  ::CloseHandle(held);
#endif
  harness.Stop();
  CHECK(failed.status == 500);
  {
    std::ifstream unchanged(config, std::ios::binary);
    const std::string current((std::istreambuf_iterator<char>(unchanged)),
                              std::istreambuf_iterator<char>());
    CHECK(current == text);
  }
}

TEST_CASE("serve API /api/transcribe posts the recording to the dictation address", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const int dead_port = pu::tests::FindFreePort();
  REQUIRE(dead_port > 0);
  const std::string dictation = "http://127.0.0.1:" + std::to_string(dead_port);

  REQUIRE(client.PostFull("/api/transcription", boost::json::object{
                                                    {"address", dictation},
                                                    {"path", "/v1/audio/transcriptions"}}).status == 200);

  const auto res = client.PostFile("/api/transcribe", std::string(44, '\0'), "audio/wav");

  CHECK(res.status != 501);
  // A dictation address nothing is listening on is the other end's fault, not this process's.
  CHECK(res.status == 502);
  CHECK(res.body.find("connect") != std::string::npos);
  CHECK(harness.EndpointRequests() == 0);
}

TEST_CASE("serve API /api/model-binding writes a reasoning effort into the agent file", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  for (const auto& [sent, expected] : std::vector<std::pair<std::string, std::string>>{
           {"off", "off"}, {"low", "low"}, {"medium", "medium"}, {"high", "high"}}) {
    const auto res = client.PostFull("/api/model-binding",
                                     boost::json::object{{"product", "ollama"},
                      {"protocol", "ollama-native"},
                                                         {"model", "test-model"},
                                                         {"reasoning_effort", sent}});
    REQUIRE(res.status == 200);
    const boost::json::value written = ModelBindingInFile(harness.Home());
    REQUIRE(written.is_object());
    CHECK(boost::json::value_to<std::string>(written.at("reasoning_effort")) == expected);
    const boost::json::value echoed = ParseJson(res.body);
    CHECK(boost::json::value_to<std::string>(echoed.at("model_binding").at("reasoning_effort")) == expected);
  }
}

TEST_CASE("serve API /api/model-binding writes auto as the word the loader reads", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  REQUIRE(client.PostFull("/api/model-binding", boost::json::object{{"product", "ollama"},
                      {"protocol", "ollama-native"},
                                                             {"model", "test-model"},
                                                             {"reasoning_effort", "high"}})
              .status == 200);
  const auto res = client.PostFull("/api/model-binding", boost::json::object{{"product", "ollama"},
                      {"protocol", "ollama-native"},
                                                                       {"model", "test-model"},
                                                                       {"reasoning_effort", "auto"}});
  REQUIRE(res.status == 200);
  const boost::json::value written = ModelBindingInFile(harness.Home());
  REQUIRE(written.is_object());
  // "auto" is the absence of a level, so the file names none at all.
  CHECK_FALSE(written.as_object().contains("reasoning_effort"));
  CHECK(boost::json::value_to<std::string>(
      ParseJson(res.body).at("model_binding").at("reasoning_effort")) == "auto");
}

TEST_CASE("serve API /api/model-binding refuses an unknown reasoning effort", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto response = client.PostFull(
      "/api/model-binding",
      boost::json::object{{"product", "deepseek"},
                          {"protocol", "chat-completions"},
                          {"model", "test-model"},
                          {"reasoning_effort", "loud"}});
  CHECK(response.status != 200);
}

TEST_CASE("serve API /api/model-binding refuses a reasoning budget where no budget exists",
          "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto res = client.PostFull("/api/model-binding", boost::json::object{{"product", "ollama"},
                                                                       {"protocol", "ollama-native"},
                                                                       {"model", "test-model"},
                                                                       {"reasoning_budget", 4096}});
  CHECK(res.status != 200);
}

TEST_CASE("serve API /api/model-binding refuses a reasoning effort on a messages endpoint",
          "[serve][api]") {
  ServeHarness harness("anthropic");
  auto client = harness.Client();

  const auto res = client.PostFull("/api/model-binding", boost::json::object{{"product", "anthropic"},
                                                                       {"protocol", "messages"},
                                                                       {"model", "test-model"},
                                                                       {"reasoning_effort", "high"}});
  CHECK(res.status != 200);

  const auto nim = client.PostFull("/api/model-binding", boost::json::object{{"product", "nim"},
                                                                             {"protocol", "messages"},
                                                                             {"model", "test-model"},
                                                                             {"reasoning_effort", "high"}});
  CHECK(nim.status != 200);
}

TEST_CASE("serve API /api/model-binding writes a typed address into the agent file", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto res = client.PostFull("/api/model-binding",
                                   boost::json::object{{"product", "ollama"},
                      {"protocol", "ollama-native"},
                                                       {"model", "test-model"},
                                                       {"address", "http://10.0.0.7:11434"}});
  REQUIRE(res.status == 200);

  const boost::json::value& endpoint = ModelBindingInFile(harness.Home());
  REQUIRE(endpoint.is_object());
  CHECK(boost::json::value_to<std::string>(endpoint.at("address")) == "http://10.0.0.7:11434");
  CHECK(boost::json::value_to<std::string>(endpoint.at("model")) == "test-model");
  CHECK(boost::json::value_to<std::string>(ParseJson(res.body).at("model_binding").at("address")) ==
        "http://10.0.0.7:11434");
}

TEST_CASE("serve API /api/model-binding writes a placeholder address as spelled", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto res = client.PostFull("/api/model-binding",
                                   boost::json::object{{"product", "openai"},
                      {"protocol", "chat-completions"},
                                                       {"model", "test-model"},
                                                       {"address", "${OPENAI_BASE_URL}"}});
  REQUIRE(res.status == 200);
  const boost::json::value written = ModelBindingInFile(harness.Home());
  REQUIRE(written.is_object());
  CHECK(boost::json::value_to<std::string>(written.at("address")) == "${OPENAI_BASE_URL}");
}

TEST_CASE("serve API /api/model-binding emptied address returns the product's default", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto res = client.PostFull("/api/model-binding",
                                   boost::json::object{{"product", "ollama"},
                      {"protocol", "ollama-native"},
                                                       {"model", "test-model"}, {"address", ""}});
  REQUIRE(res.status == 200);
  const boost::json::value& endpoint = ModelBindingInFile(harness.Home());
  REQUIRE(endpoint.is_object());
  CHECK(boost::json::value_to<std::string>(endpoint.at("address")) ==
        pu::products::DefaultAddressFor(pu::products::ProductId::kOllama));
  CHECK(boost::json::value_to<std::string>(ParseJson(res.body).at("model_binding").at("address")) ==
        pu::products::DefaultAddressFor(pu::products::ProductId::kOllama));
}

TEST_CASE("serve API /api/model-binding refuses an address that is not a destination", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();
  const std::string written =
      boost::json::value_to<std::string>(ModelBindingInFile(harness.Home()).as_object().at("address"));

  const auto bare = client.PostFull("/api/model-binding",
                                    boost::json::object{{"product", "ollama"},
                      {"protocol", "ollama-native"},
                                                        {"model", "test-model"},
                                                        {"address", "127.0.0.1:11434"}});
  CHECK(bare.status == 400);
  CHECK(StartsWith(ParseJson(bare.body).at("error"), "'address' must start with http:// or https://"));

  const auto spaced = client.PostFull("/api/model-binding",
                                      boost::json::object{{"product", "ollama"},
                      {"protocol", "ollama-native"},
                                                          {"model", "test-model"},
                                                          {"address", "http://1.2.3.4 :80"}});
  CHECK(spaced.status == 400);

  CHECK(boost::json::value_to<std::string>(
            ModelBindingInFile(harness.Home()).as_object().at("address")) == written);
}

TEST_CASE("serve API /api/model-binding keeps no address across a product change", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();
  REQUIRE(client.PostFull("/api/model-binding",
                          boost::json::object{{"product", "ollama"},
                      {"protocol", "ollama-native"}, {"model", "test-model"},
                                              {"address", "http://10.0.0.7:11434"}}).status == 200);

  const auto res = client.PostFull("/api/model-binding",
                                   boost::json::object{{"product", "openai"},
                      {"protocol", "chat-completions"},
                                                       {"model", "test-model"}});
  REQUIRE(res.status == 200);
  const boost::json::value& endpoint = ModelBindingInFile(harness.Home());
  REQUIRE(endpoint.is_object());
  CHECK(boost::json::value_to<std::string>(endpoint.at("product")) == "openai");
  CHECK(boost::json::value_to<std::string>(endpoint.at("address")) != "http://10.0.0.7:11434");
  CHECK(boost::json::value_to<std::string>(ParseJson(res.body).at("model_binding").at("address")) ==
        pu::products::DefaultAddressFor(pu::products::ProductId::kOpenAI));
}

TEST_CASE("serve API /api/products lists every product this build carries", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto j = ParseJson(client.Get("/api/products"));
  const auto& products = j.at("products").as_array();
  REQUIRE(products.size() == 7);
  const std::vector<std::string> wanted = {"ollama", "openai", "deepseek", "nim",
                                           "workbuddy", "anthropic", "llamacpp"};
  for (const std::string& name : wanted) {
    bool saw = false;
    for (const auto& product : products) {
      if (product.as_string() == name) saw = true;
    }
    REQUIRE(saw);
  }
  const auto& routes = j.at("routes").as_object();
  CHECK(routes.size() == products.size());
  CHECK(routes.at("ollama").as_array().size() == 2);
  CHECK(routes.at("workbuddy").as_array().size() == 1);
  CHECK(routes.at("openai").as_array().size() == 2);
  CHECK(routes.at("nim").as_array().size() == 3);
  CHECK(routes.at("deepseek").as_array().size() == 3);
}

TEST_CASE("serve API /api/products says what each product's address is",
          "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto j = ParseJson(client.Get("/api/products"));
  REQUIRE(j.at("success") == true);
  const auto& products = j.at("products").as_array();
  const auto& routes = j.at("routes").as_object();
  CHECK(routes.size() == products.size());
  for (const auto& product : products) {
    const std::string name = boost::json::value_to<std::string>(product);
    REQUIRE(routes.contains(name));
    const auto& variants = routes.at(name).as_array();
    REQUIRE_FALSE(variants.empty());
    for (const auto& variant : variants) {
      const auto& route = variant.as_object();
      CHECK(route.contains("protocol"));
      CHECK_FALSE(boost::json::value_to<std::string>(route.at("address")).empty());
    }
  }
  const auto& openai = routes.at("openai").as_array().front().as_object();
  CHECK(boost::json::value_to<std::string>(openai.at("address")) ==
        pu::products::DefaultAddressFor(pu::products::ProductId::kOpenAI));
}

TEST_CASE("serve API /api/model-binding names the products when it refuses a name that is none",
          "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();
  const std::string written =
      boost::json::value_to<std::string>(ModelBindingInFile(harness.Home()).as_object().at("address"));

  const auto res = client.PostFull(
      "/api/model-binding", boost::json::object{{"product", "gpt"}, {"model", "test-model"}});
  REQUIRE(res.status == 400);
  const std::string error = boost::json::value_to<std::string>(ParseJson(res.body).at("error"));
  CHECK(error.find("Unknown product: gpt") != std::string::npos);
  for (const std::string_view name : {"ollama", "openai", "deepseek", "anthropic"}) {
    CHECK(error.find(name) != std::string::npos);
  }
  CHECK(boost::json::value_to<std::string>(
            ModelBindingInFile(harness.Home()).as_object().at("address")) == written);
}

TEST_CASE("serve API /api/settings names every setting and where it came from",
          "[serve][api]") {
  ServeHarness harness("openai");
  auto client = harness.Client();

  const auto j = ParseJson(client.Get("/api/settings"));
  REQUIRE(j.at("success") == true);
  const auto& settings = j.at("settings").as_array();
  REQUIRE(settings.size() == 3);

  bool saw_reasoning = false;
  for (const auto& setting : settings) {
    const std::string name = boost::json::value_to<std::string>(setting.at("name"));
    CHECK(boost::json::value_to<std::string>(setting.at("source")) == "agent");
    if (name == "reasoning_effort") {
      saw_reasoning = true;
      CHECK(setting.at("value") == "auto");
    }
  }
  CHECK(saw_reasoning);

  const auto session_j = ParseJson(client.Get("/api/session"));
  REQUIRE(session_j.at("settings").as_array().size() == 3);
}

TEST_CASE("serve API /api/settings accepts a value and reports it as the session's",
          "[serve][api]") {
  ServeHarness harness("deepseek");
  auto client = harness.Client();

  auto set_j = ParseJson(client.Post("/api/settings",
                                     boost::json::object{{"name", "reasoning_effort"}, {"value", "high"}}));
  REQUIRE(set_j.at("success") == true);
  bool reasoning_from_session = false;
  for (const auto& setting : set_j.at("settings").as_array()) {
    if (setting.at("name") != "reasoning_effort") continue;
    reasoning_from_session = true;
    CHECK(setting.at("value") == "high");
    CHECK(setting.at("source") == "session");
    CHECK(setting.at("agent_value") == "auto");
  }
  CHECK(reasoning_from_session);

  const auto after = ParseJson(client.Get("/api/session"));
  REQUIRE(after.at("reasoning_effort") == "high");
  REQUIRE(after.at("reasoning_effort_override") == "high");

  auto cleared =
      ParseJson(client.Post("/api/settings", boost::json::object{{"name", "reasoning_effort"}}));
  REQUIRE(cleared.at("success") == true);
  const auto back = ParseJson(client.Get("/api/session"));
  REQUIRE(back.at("reasoning_effort") == "auto");
  REQUIRE_FALSE(back.as_object().count("reasoning_effort_override") == 1);
}

TEST_CASE("serve API /api/settings reset drops every override", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto set = client.PostFull(
      "/api/settings", boost::json::object{{"name", "temperature"}, {"value", 0.25}});
  REQUIRE(set.status == 200);
  REQUIRE(ParseJson(set.body).at("settings").as_array().size() == 3);

  const auto session_j = ParseJson(client.Get("/api/session"));
  bool temperature_from_session = false;
  for (const auto& setting : session_j.at("settings").as_array()) {
    if (setting.at("name") != "temperature") continue;
    temperature_from_session = true;
    CHECK(setting.at("value") == 0.25);
    CHECK(setting.at("source") == "session");
  }
  CHECK(temperature_from_session);

  const auto reset = client.PostFull("/api/settings/reset", boost::json::object{});
  REQUIRE(reset.status == 200);
  const auto reset_j = ParseJson(reset.body);
  for (const auto& setting : reset_j.at("settings").as_array()) {
    CHECK(boost::json::value_to<std::string>(setting.at("source")) == "agent");
  }
}

TEST_CASE("serve API /api/settings refuses a value the setting cannot take", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto unknown = client.PostFull(
      "/api/settings", boost::json::object{{"name", "sandbox_root"}, {"value", "/"}});
  REQUIRE(unknown.status == 400);
  CHECK(unknown.body.find("Unknown setting") != std::string::npos);

  const auto not_a_number = client.PostFull(
      "/api/settings", boost::json::object{{"name", "temperature"}, {"value", "hot"}});
  REQUIRE(not_a_number.status == 400);
  CHECK(not_a_number.body.find("must be a number") != std::string::npos);

  const auto out_of_range = client.PostFull(
      "/api/settings", boost::json::object{{"name", "temperature"}, {"value", 3.0}});
  REQUIRE(out_of_range.status == 400);
  CHECK(out_of_range.body.find("between 0 and 2") != std::string::npos);

  const auto old_reasoning_word = client.PostFull(
      "/api/settings", boost::json::object{{"name", "reasoning_effort"}, {"value", "default"}});
  REQUIRE(old_reasoning_word.status == 400);
  CHECK(old_reasoning_word.body.find("unknown reasoning effort") != std::string::npos);

  const auto missing = client.PostFull("/api/settings", boost::json::object{});
  REQUIRE(missing.status == 400);
  CHECK(missing.body.find("Missing or invalid 'name'") != std::string::npos);

  const auto malformed = client.PostRaw("/api/settings", "not json");
  REQUIRE(malformed.status == 400);
}

TEST_CASE("serve API invalid JSON returns 400", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto res = client.PostRaw("/api/settings", "not json");

  REQUIRE(res.status == 400);
  auto j = ParseJson(res.body);
  REQUIRE(j.at("success") == false);
  // The words are the parser's own; nothing relabels them on the way out.
  REQUIRE(j.at("error").as_string() == JsonParserWords("not json"));
}

TEST_CASE("serve API /api/rewind steps the session back", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  pu::Conversation& conversation = session->Messages();
  Append(conversation, "user", "one");
  Append(conversation, "assistant", "two");
  Append(conversation, "user", "three");

  auto stepped = client.PostFull("/api/rewind", boost::json::object{{"turn", 3}});
  REQUIRE(stepped.status == 200);
  REQUIRE(ParseJson(stepped.body).at("success") == true);

  auto history = HistoryOf(client);
  REQUIRE(history.as_array().size() == 2);
  const boost::json::array& blocks = history.as_array()[1].at("output_blocks").as_array();
  REQUIRE(blocks.size() == 1);
  REQUIRE(blocks[0].at("kind") == "text");
  REQUIRE(blocks[0].at("text") == "two");
}

TEST_CASE("serve API /api/rewind refuses a turn that is not there", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  Append(session->Messages(), "user", "one");

  auto missing = client.PostFull("/api/rewind", boost::json::object{});
  REQUIRE(missing.status == 400);
  REQUIRE(StartsWith(ParseJson(missing.body).at("error"), "Missing or invalid 'turn'"));

  auto past_end = client.PostFull("/api/rewind", boost::json::object{{"turn", 9}});
  REQUIRE(past_end.status == 400);
  REQUIRE(StartsWith(ParseJson(past_end.body).at("error"), "No such turn"));

  auto malformed = client.PostRaw("/api/rewind", "not json");
  REQUIRE(malformed.status == 400);
  REQUIRE(ParseJson(malformed.body).at("error").as_string() == JsonParserWords("not json"));

  REQUIRE(HistoryOf(client).as_array().size() == 1);
}

TEST_CASE("serve API /api/rewind refuses while a tool call is pending", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  auto session = harness.RuntimeRef().DefaultSession();
  REQUIRE(session != nullptr);
  pu::Conversation& conversation = session->Messages();
  Append(conversation, "user", "one");

  pu::ChatMessage assistant;
  assistant.role = "assistant";
  assistant.output_blocks.push_back(ToolBlock("call_1", "read_file", boost::json::object{}));
  conversation.Append(assistant);
  REQUIRE(conversation.HasPendingToolCalls());

  auto refused = client.PostFull("/api/rewind", boost::json::object{{"turn", 1}});

  REQUIRE(refused.status == 400);
  REQUIRE(ParseJson(refused.body).at("success") == false);
}

TEST_CASE("every route states the audience it answers, and none of them silently widened",
          "[serve][api][rules]") {
  const auto routes = pu::serve::detail::HttpRoutes();
  REQUIRE_FALSE(routes.empty());

  const std::set<std::string> kLoopbackOnly;

  for (const pu::serve::detail::Route& route : routes) {
    const std::string target{route.target};
    INFO(target);
    if (kLoopbackOnly.count(target) > 0) {
      CHECK(route.audience == pu::serve::detail::Audience::kLoopback);
      continue;
    }
    CHECK(route.audience == pu::serve::detail::Audience::kAnyone);
  }
}

TEST_CASE("an audience admits a caller by the two questions it can fail", "[serve][api][rules]") {
  using pu::serve::detail::Admission;
  using pu::serve::detail::Admit;
  using pu::serve::detail::Audience;

  CHECK(Admit(Audience::kAnyone, "192.168.1.10") == Admission::kAllowed);
  CHECK(Admit(Audience::kAnyone, "") == Admission::kAllowed);

  CHECK(Admit(Audience::kLoopback, "127.0.0.1") == Admission::kAllowed);
  CHECK(Admit(Audience::kLoopback, "::1") == Admission::kAllowed);
  CHECK(Admit(Audience::kLoopback, "192.168.1.10") == Admission::kNotFromHere);
  CHECK(Admit(Audience::kLoopback, "") == Admission::kNotFromHere);
}


TEST_CASE("serve page files are mounted and served from the web directory", "[serve][page]") {
  const fs::path web = fs::temp_directory_path() / "pu_serve_web_fixture";
  std::error_code ec;
  fs::remove_all(web, ec);
  fs::create_directories(web, ec);
  REQUIRE_FALSE(ec);

  const auto write_page = [&](const std::string& name, const std::string& body) {
    std::ofstream file(web / name, std::ios::binary | std::ios::trunc);
    REQUIRE(file.is_open());
    file << body;
    REQUIRE(file.good());
  };
  write_page("index.html", "<!doctype html>fixture index");
  write_page("style.css", ":root{--column:720px}");
  write_page("app.js", "const APP = true;");
  write_page("panel.js", "const PANEL = true;");

  const ScopedEnvVar web_dir("PU_WEB_DIR", web.string());

  ServeHarness harness;
  auto client = harness.Client();

  const HttpResponse root = client.GetRaw("/");
  CHECK(root.status == 200);
  CHECK(root.body == "<!doctype html>fixture index");

  const HttpResponse explicit_index = client.GetRaw("/index.html");
  CHECK(explicit_index.status == 200);
  CHECK(explicit_index.body == "<!doctype html>fixture index");

  const HttpResponse css = client.GetRaw("/style.css");
  CHECK(css.status == 200);
  CHECK(css.body == ":root{--column:720px}");

  const HttpResponse script = client.GetRaw("/app.js");
  CHECK(script.status == 200);
  CHECK(script.body == "const APP = true;");

  const HttpResponse panel = client.GetRaw("/panel.js");
  CHECK(panel.status == 200);
  CHECK(panel.body == "const PANEL = true;");

  const HttpResponse unmounted = client.GetRaw("/secret.txt");
  CHECK(unmounted.status == 404);

  fs::remove_all(web, ec);
}

TEST_CASE("serve page files are found beside the executable", "[serve][page]") {
  const fs::path exe_dir = pu::serve::detail::ExecutableDir();
  REQUIRE_FALSE(exe_dir.empty());
  REQUIRE(fs::is_directory(exe_dir));

  const fs::path web = exe_dir / "web";
  std::error_code ec;
  fs::remove_all(web, ec);
  BesideTheExecutable beside(web);
  REQUIRE_FALSE(beside.failed());

  {
    std::ofstream file(web / "index.html", std::ios::binary | std::ios::trunc);
    REQUIRE(file.is_open());
    file << "<!doctype html>beside the executable";
    REQUIRE(file.good());
  }

  const ScopedEnvVar unset_web_dir("PU_WEB_DIR", "");

  ServeHarness harness;
  auto client = harness.Client();

  const HttpResponse root = client.GetRaw("/");
  CHECK(root.status == 200);
  CHECK(root.body == "<!doctype html>beside the executable");
}

TEST_CASE("serve API /api/attachment answers with the stored bytes", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const std::string png("\x89PNG\r\n\x1a\n\x00\x01\x02", 12);
  const std::string id = harness.RuntimeRef().AttachPayload(png, "image/png", "shot.png");
  REQUIRE_FALSE(id.empty());

  const HttpResponse response = client.GetRaw("/api/attachment?id=" + id);
  REQUIRE(response.status == 200);
  REQUIRE(response.body == png);
}

TEST_CASE("serve API /api/attachment answers 404 for a buffer it no longer holds",
          "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const HttpResponse response = client.GetRaw("/api/attachment?id=a0000-p99");
  REQUIRE(response.status == 404);
}
TEST_CASE("serve API /api/attachment stores an upload under the name it was given",
          "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const std::string png("\x89PNG\r\n\x1a\n\x00\x01\x02", 12);
  const auto stored = client.PostFile("/api/attachment", png, "image/png", "my%20shot.png");
  REQUIRE(stored.status == 200);

  const auto reply = ParseJson(stored.body);
  CHECK(reply.at("media_type").as_string() == "image/png");
  CHECK(reply.at("name").as_string() == "my shot.png");

  const HttpResponse back =
      client.GetRaw("/api/attachment?id=" + std::string(reply.at("id").as_string()));
  REQUIRE(back.status == 200);
  CHECK(back.body == png);
}

TEST_CASE("serve API /api/attachment stores a type no product on this build carries",
          "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const HttpResponse stored =
      client.PostFile("/api/attachment", "#!/bin/sh\n", "application/x-sh", "run.sh");
  CHECK(stored.status == 200);
}

TEST_CASE("serve API /api/capabilities names the kinds the product in force carries",
          "[serve][api]") {
  {
    ServeHarness harness("anthropic");
    auto client = harness.Client();

    const HttpResponse answer = client.GetRaw("/api/capabilities");
    REQUIRE(answer.status == 200);
    const auto body = ParseJson(answer.body);
    const auto& kinds = body.at("kinds").as_array();
    CHECK(std::find_if(kinds.begin(), kinds.end(), [](const boost::json::value& kind) {
            return kind.as_string() == "file";
          }) != kinds.end());
    CHECK(body.at("accept").as_string().find("application/pdf") != std::string::npos);
  }
  {
    ServeHarness harness("ollama");
    auto client = harness.Client();

    const auto body = ParseJson(client.GetRaw("/api/capabilities").body);
    const auto& kinds = body.at("kinds").as_array();
    CHECK(std::find_if(kinds.begin(), kinds.end(), [](const boost::json::value& kind) {
            return kind.as_string() == "file";
          }) == kinds.end());
    CHECK(body.at("accept").as_string().find("application/pdf") == std::string::npos);
  }
}

TEST_CASE("serve API /api/products names the reasoning words a route reads", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto j = ParseJson(client.Get("/api/products"));
  const auto& routes = j.at("routes").as_object();
  auto efforts = [&](std::string_view product, std::string_view protocol) {
    for (const auto& item : routes.at(std::string(product)).as_array()) {
      const auto& route = item.as_object();
      if (boost::json::value_to<std::string>(route.at("protocol")) == protocol) {
        return boost::json::value_to<std::vector<std::string>>(route.at("efforts"));
      }
    }
    FAIL("route not found");
    return std::vector<std::string>{};
  };

  CHECK(efforts("workbuddy", "chat-completions") ==
        std::vector<std::string>{"off", "minimal", "low", "medium", "high", "xhigh", "max"});
  CHECK(efforts("nim", "responses") ==
        std::vector<std::string>{"off", "minimal", "low", "medium", "high", "xhigh", "max"});
  CHECK(efforts("openai", "chat-completions") ==
        std::vector<std::string>{"off", "minimal", "low", "medium", "high", "xhigh", "max", "ultra"});
  CHECK(efforts("deepseek", "responses") ==
        std::vector<std::string>{"off", "minimal", "low", "medium", "high", "xhigh", "max", "ultra"});
  CHECK(efforts("anthropic", "messages").empty());
  CHECK(efforts("nim", "messages").empty());
  CHECK(efforts("deepseek", "messages").empty());
}

TEST_CASE("serve API /api/products says what a protocol can carry", "[serve][api]") {
  ServeHarness harness;
  auto client = harness.Client();

  const auto j = ParseJson(client.Get("/api/products"));
  const auto& routes = j.at("routes").as_object();
  const auto& variants = routes.at("openai").as_array();

  auto capability = [&](std::string_view protocol, std::string_view key) {
    for (const auto& item : variants) {
      const auto& route = item.as_object();
      if (boost::json::value_to<std::string>(route.at("protocol")) == protocol) {
        return route.at("capabilities").at(std::string(key)).as_bool();
      }
    }
    FAIL("protocol not found");
    return false;
  };

  CHECK(capability("chat-completions", "server_state") == false);
  CHECK(capability("responses", "structured_output") == true);
  CHECK(capability("responses", "server_state") == false);

  const auto& nim = routes.at("nim").as_array();
  auto nim_capability = [&](std::string_view protocol, std::string_view key) {
    for (const auto& item : nim) {
      const auto& route = item.as_object();
      if (boost::json::value_to<std::string>(route.at("protocol")) == protocol) {
        return route.at("capabilities").at(std::string(key)).as_bool();
      }
    }
    FAIL("protocol not found");
    return false;
  };
  CHECK(nim_capability("responses", "server_state") == false);

  const auto& deepseek = routes.at("deepseek").as_array();
  auto deepseek_capability = [&](std::string_view protocol, std::string_view key) {
    for (const auto& item : deepseek) {
      const auto& route = item.as_object();
      if (boost::json::value_to<std::string>(route.at("protocol")) == protocol) {
        return route.at("capabilities").at(std::string(key)).as_bool();
      }
    }
    FAIL("protocol not found");
    return false;
  };
  CHECK(deepseek_capability("responses", "server_state") == false);
  CHECK(deepseek_capability("messages", "server_state") == false);
}
