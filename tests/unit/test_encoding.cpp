// SPDX-License-Identifier: GPL-3.0-only
#include "pu/common/error.hpp"
#include "pu/config/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/mcp/error.hpp"
#include "pu/net/error.hpp"
#include "pu/session/error.hpp"
#include "pu/serve/error.hpp"
#include "pu/net/error.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>

#include "pu/core/cancel.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/process.hpp"
#include "pu/core/text.hpp"
#include "pu/mcp/stdio_transport.hpp"
#include "pu/agent_tools/tool.hpp"

#include <boost/json.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <iostream>
#include <sstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace pu;

namespace {

namespace fs = std::filesystem;

class FileEmitter {
 public:
  explicit FileEmitter(const std::string& bytes) {
    static std::atomic<int> counter{0};
    path_ = fs::temp_directory_path() /
            ("pu_encoding_" + std::to_string(counter.fetch_add(1)) + ".bin");
    std::ofstream out(path_, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
#ifdef _WIN32
    command_ = "cmd";
    args_ = {"/c", "type", path_.string()};
#else
    command_ = "cat";
    args_ = {path_.string()};
#endif
  }

  ~FileEmitter() {
    std::error_code ec;
    fs::remove(path_, ec);
  }

  FileEmitter(const FileEmitter&) = delete;
  FileEmitter& operator=(const FileEmitter&) = delete;

  const std::string& command() const { return command_; }
  const std::vector<std::string>& args() const { return args_; }

 private:
  fs::path path_;
  std::string command_;
  std::vector<std::string> args_;
};

std::string CaptureFirstLine(const std::string& command, const std::vector<std::string>& args) {
  mcp::StdioTransport transport(command, args);
  std::mutex mutex;
  std::condition_variable ready;
  std::string received;
  transport.Start([&](const std::string& line) {
    std::lock_guard<std::mutex> lock(mutex);
    if (received.empty()) received = line;
    ready.notify_one();
  });

  std::unique_lock<std::mutex> lock(mutex);
  ready.wait_for(lock, std::chrono::seconds(10), [&] { return !received.empty(); });
  lock.unlock();
  transport.Stop();
  return received;
}

}  // namespace

TEST_CASE("IsValidUtf8 accepts ASCII and well-formed sequences", "[text]") {
  REQUIRE(text::IsValidUtf8(""));
  REQUIRE(text::IsValidUtf8("plain ascii"));
  REQUIRE(text::IsValidUtf8("\xE4\xB8\xAD"));      // U+4E2D, 3 bytes
  REQUIRE(text::IsValidUtf8("\xF0\x9F\x98\x80"));  // U+1F600, 4 bytes
  REQUIRE(text::IsValidUtf8("mixed \xE4\xB8\xAD ascii"));
}

TEST_CASE("IsValidUtf8 rejects malformed sequences", "[text]") {
  REQUIRE_FALSE(text::IsValidUtf8("\xB2\xBB"));          // GBK "not", illegal lead
  REQUIRE_FALSE(text::IsValidUtf8("\xE4\xB8"));          // truncated 3-byte
  REQUIRE_FALSE(text::IsValidUtf8("\xC0\x80"));          // overlong NUL
  REQUIRE_FALSE(text::IsValidUtf8("\xED\xA0\x80"));      // surrogate U+D800
  REQUIRE_FALSE(text::IsValidUtf8("\xF5\x80\x80\x80"));  // above U+10FFFF
  REQUIRE_FALSE(text::IsValidUtf8("\xFF"));
  REQUIRE_FALSE(text::IsValidUtf8("ok \xB2\xBB ok"));
}

TEST_CASE("SanitizeUtf8 repairs malformed input and keeps valid text", "[text]") {
  const std::string gbk_text = "error: \xB2\xBB\xCA\xC7 command";
  REQUIRE_FALSE(text::IsValidUtf8(gbk_text));

  const std::string repaired = text::SanitizeUtf8(gbk_text);
  REQUIRE(text::IsValidUtf8(repaired));
  REQUIRE(repaired.find("error: ") == 0);
  REQUIRE(repaired.find(" command") != std::string::npos);
  REQUIRE(repaired.find(text::kUtf8ReplacementCharacter) != std::string::npos);
}

TEST_CASE("SanitizeUtf8 leaves valid input untouched", "[text]") {
  const std::string valid = "ascii \xE4\xB8\xAD\xE6\x96\x87 tail";
  REQUIRE(text::SanitizeUtf8(valid) == valid);
  REQUIRE(text::SanitizeUtf8("") == "");
}

TEST_CASE("EncodeBase64 matches the standard vectors", "[text]") {
  REQUIRE(text::EncodeBase64("") == "");
  REQUIRE(text::EncodeBase64("f") == "Zg==");
  REQUIRE(text::EncodeBase64("fo") == "Zm8=");
  REQUIRE(text::EncodeBase64("foo") == "Zm9v");
  REQUIRE(text::EncodeBase64("foob") == "Zm9vYg==");
  REQUIRE(text::EncodeBase64("fooba") == "Zm9vYmE=");
  REQUIRE(text::EncodeBase64("foobar") == "Zm9vYmFy");
}

TEST_CASE("EncodeBase64 reads bytes as unsigned", "[text]") {
  REQUIRE(text::EncodeBase64(std::string_view("\xFF\xFE\xFD", 3)) == "//79");
  REQUIRE(text::EncodeBase64(std::string_view("\x80\x00\x00", 3)) == "gAAA");
  REQUIRE(text::EncodeBase64(std::string_view("\x00\x00\xFF", 3)) == "AAD/");

  REQUIRE(text::EncodeBase64(std::string_view("\xFF\xFF\xFF", 3)) == "////");
  REQUIRE(text::EncodeBase64(std::string_view("\x00\x00\x00", 3)) == "AAAA");
}

TEST_CASE("EncodeBase64 produces padded output of the stated length", "[text]") {
  for (std::size_t size = 0; size <= 10; ++size) {
    const std::string bytes(size, '\xAB');
    const std::string encoded = text::EncodeBase64(bytes);
    REQUIRE(encoded.size() == ((size + 2) / 3) * 4);
    REQUIRE(encoded.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                      "abcdefghijklmnopqrstuvwxyz"
                                      "0123456789+/=") == std::string::npos);
  }
}

TEST_CASE("Tool results parse back when the output is not UTF-8", "[tools][text]") {
  const std::string gbk_stdout = "\xB2\xBB\xCA\xC7\xC4\xDA\xB2\xBF\xBB\xF2";

  const std::string result =
      agent_tools::MakeToolResultJson(false, gbk_stdout, "Command failed (exit 1)", 1);

  const auto j = boost::json::parse(result);
  REQUIRE(j.at("success") == false);
  REQUIRE(j.at("exit_code") == 1);
  REQUIRE(text::IsValidUtf8(boost::json::value_to<std::string>(j.at("output"))));
  REQUIRE(text::IsValidUtf8(boost::json::value_to<std::string>(j.at("output"))));

  const auto parsed = agent_tools::ParseToolResult(result);
  REQUIRE(parsed.valid);
  REQUIRE_FALSE(parsed.success);
  REQUIRE(parsed.exit_code == 1);
}

TEST_CASE("Tool results keep valid text byte for byte", "[tools][text]") {
  const std::string utf8_stdout = "success \xE4\xB8\xAD\xE6\x96\x87";
  const std::string result = agent_tools::MakeToolResultJson(true, utf8_stdout, "", 0);

  const auto j = boost::json::parse(result);
  REQUIRE(boost::json::value_to<std::string>(j.at("output")) == utf8_stdout);
}

TEST_CASE("Run returns valid UTF-8 for localized shell output", "[exec][text]") {
  const std::string output =
      pu::core::Run("nonexistent_command_pu_encoding_test", pu::CancelToken{}, "", 0).captured.text;

  REQUIRE_FALSE(output.empty());
  REQUIRE(text::IsValidUtf8(output));
}

TEST_CASE("Process output decoding repairs non-UTF-8 pipe text", "[platform][text]") {
  const std::string piped = "\xD6\xD0\xCE\xC4";
  REQUIRE_FALSE(text::IsValidUtf8(piped));

  const std::string decoded = pu::platform::FromPipedOutput(piped);
  REQUIRE(text::IsValidUtf8(decoded));
#ifdef _WIN32
  if (GetACP() == 936) REQUIRE(decoded == "\xE4\xB8\xAD\xE6\x96\x87");
#endif
}

TEST_CASE("Process output decoding leaves UTF-8 untouched", "[platform][text]") {
  const std::string utf8 = "\xE4\xB8\xAD\xE6\x96\x87";

  bool piped_pass_through = true;
  bool console_pass_through = true;
#ifdef _WIN32
  piped_pass_through = (GetACP() == CP_UTF8);
  console_pass_through = (GetConsoleOutputCP() == CP_UTF8);
#endif

  if (piped_pass_through) REQUIRE(pu::platform::FromPipedOutput(utf8) == utf8);
  if (console_pass_through) REQUIRE(pu::platform::FromConsoleOutput(utf8) == utf8);

  REQUIRE(text::IsValidUtf8(pu::platform::FromPipedOutput(utf8)));
  REQUIRE(text::IsValidUtf8(pu::platform::FromConsoleOutput(utf8)));
}

TEST_CASE("Process output decoding always yields valid UTF-8", "[platform][text]") {
  const std::string undecodable = "ok \xFF\xFE tail";
  REQUIRE(text::IsValidUtf8(pu::platform::FromPipedOutput(undecodable)));
  REQUIRE(text::IsValidUtf8(pu::platform::FromConsoleOutput(undecodable)));
  REQUIRE(pu::platform::FromPipedOutput("") == "");
}

TEST_CASE("MCP stdio transport delivers code-page bytes as UTF-8", "[mcp][text]") {
  const FileEmitter emitter("\xD6\xD0\xCE\xC4\n");

  const std::string received = CaptureFirstLine(emitter.command(), emitter.args());

  REQUIRE_FALSE(received.empty());
  REQUIRE(text::IsValidUtf8(received));
#ifdef _WIN32
  if (GetACP() == 936) REQUIRE(received == "\xE4\xB8\xAD\xE6\x96\x87");
#endif
}

TEST_CASE("A transport error is read back as its reason", "[text][errors]") {
  // The door a foreign code passes through is the HTTP client's, so a connection refused
  // arrives here already pu::net; the text a reader sees is still the library's.
  const std::error_code refused = pu::net::make_error_code(pu::net::errc::unreachable);
  REQUIRE(refused == pu::net::errc::unreachable);

  // The code carries the reason; what() only carries what the throw site said, and
  // libraries differ on whether they append the category's message to it.
  try {
    throw std::system_error{pu::net::make_error_code(pu::net::errc::unreachable), "connect"};
  } catch (const std::system_error& e) {
    REQUIRE(e.code() == pu::net::errc::unreachable);
    REQUIRE(e.code().message() == "the provider could not be reached");
    REQUIRE(std::string(e.what()).find("connect") != std::string::npos);
  }
}

TEST_CASE("A prompted default is taken by a blank line", "[platform][prompt]") {
  if (pu::platform::StdinIsTerminal()) return;

  std::istringstream blank("\n");
  std::istringstream typed("https://example.test/v1\n");
  std::istringstream nothing("");
  std::streambuf* saved = std::cin.rdbuf();

  std::cin.rdbuf(blank.rdbuf());
  const auto [got_default, default_answer] =
      pu::platform::ReadLineWithDefault("URL", "http://localhost:11434");
  REQUIRE(got_default);
  REQUIRE(default_answer == "http://localhost:11434");

  std::cin.rdbuf(typed.rdbuf());
  const auto [got_typed, typed_answer] =
      pu::platform::ReadLineWithDefault("URL", "http://localhost:11434");
  REQUIRE(got_typed);
  REQUIRE(typed_answer == "https://example.test/v1");

  std::cin.rdbuf(nothing.rdbuf());
  const auto [got_eof, eof_answer] =
      pu::platform::ReadLineWithDefault("URL", "http://localhost:11434");
  REQUIRE_FALSE(got_eof);
  REQUIRE(eof_answer == "http://localhost:11434");

  std::cin.rdbuf(saved);
}
