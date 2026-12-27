// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <cstdio>

#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <iostream>
#include <string>

#include "cli/cli.hpp"
#include "pu/session/session.hpp"

#include "tests/mocks/test_helpers.hpp"

namespace {

namespace fs = std::filesystem;

class CapturedStdout {
 public:
  CapturedStdout() { old_ = std::cout.rdbuf(buffer_.rdbuf()); }
  ~CapturedStdout() { std::cout.rdbuf(old_); }
  std::string text() const { return buffer_.str(); }

 private:
  std::ostringstream buffer_;
  std::streambuf* old_ = nullptr;
};

class TempWorkspace {
 public:
  TempWorkspace() {
    static int counter = 0;
    static std::mt19937 engine{std::random_device{}()};
    root_ = fs::temp_directory_path() /
            ("pu_check_" + std::to_string(engine()) + "_" + std::to_string(counter++));
    fs::create_directories(root_ / ".pu");
  }
  ~TempWorkspace() {
    std::error_code ec;
    fs::remove_all(root_, ec);
  }

  fs::path Write(const std::string& text) const {
    const fs::path path = root_ / ".pu" / "agents.json";
    std::ofstream(path) << text;
    return path;
  }

  const fs::path& root() const { return root_; }

 private:
  fs::path root_;
};

int RunCheckOf(const fs::path& config, const fs::path& workspace) {
  CapturedStdout capture;
  return pu::cli::RunCheck(config.string(), workspace);
}

}  // namespace

TEST_CASE("A product's address is printed as the value that will be used", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(
      R"({"name":"a","model_binding":{"product": "deepseek", "protocol": "chat-completions","model":"m","context_window":8192}})"
  );

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 0);

  const std::string out = capture.text();
  REQUIRE(out.find("product      deepseek") != std::string::npos);
  REQUIRE(out.find("address         ") != std::string::npos);
  REQUIRE(out.find("(default for this product)") == std::string::npos);
}

TEST_CASE("A sandbox root is printed as the directory it resolves to", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(
      R"({"name":"a","model_binding":{"product": "ollama", "protocol": "ollama-native","address":"http://h:1","model":"m","context_window":8192},"security":{"sandbox_root":"."}})"
  );

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 0);

  std::error_code ec;
  const fs::path printed = fs::weakly_canonical(workspace.root(), ec);
  REQUIRE_FALSE(ec);
  REQUIRE(capture.text().find("sandbox      " + printed.string()) != std::string::npos);
}

TEST_CASE("A product whose variable is not set is called out", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(
      R"({"name":"a","model_binding":{"product": "workbuddy", "protocol": "chat-completions","address":"http://h:1","model":"m","context_window":8192}})"
  );

  pu::tests::ScopedEnvVar env("TENCENT_API_KEY", "");

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 0);

  const std::string out = capture.text();
  REQUIRE(out.find("api_key      (from TENCENT_API_KEY: not set)") != std::string::npos);
  REQUIRE(out.find("TENCENT_API_KEY is not set") != std::string::npos);
}

TEST_CASE("Ollama's key requirement belongs to its route", "[check]") {
  TempWorkspace workspace;
  pu::tests::ScopedEnvVar env("OLLAMA_API_KEY", "");

  const fs::path local = workspace.Write(
      R"({"name":"a","model_binding":{"product":"ollama","protocol":"ollama-native","address":"http://h:1","model":"m","context_window":8192}})"
  );
  CapturedStdout local_output;
  REQUIRE(pu::cli::RunCheck(local.string(), workspace.root()) == 0);
  REQUIRE(local_output.text().find("OLLAMA_API_KEY is not set") == std::string::npos);

  const fs::path cloud = workspace.Write(
      R"({"name":"a","model_binding":{"product":"ollama","protocol":"chat-completions","address":"https://ollama.com/v1","model":"m","context_window":8192}})"
  );
  CapturedStdout cloud_output;
  REQUIRE(pu::cli::RunCheck(cloud.string(), workspace.root()) == 0);
  REQUIRE(cloud_output.text().find("OLLAMA_API_KEY is not set") != std::string::npos);
}

TEST_CASE("A field this build ignores is refused", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(
      R"({"name":"a","model_binding":{"product": "ollama", "protocol": "ollama-native","address":"http://h:1","model":"m","context_window":8192},"security":{"history_compaction":true},"mystery":1}})"
  );

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 1);
}

TEST_CASE("A file that sets every field it can is called out for none of them", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(R"({
    "name": "a",
      "description": "d",
      "system_prompt": "s",
      "model_binding": {
        "product": "ollama", "protocol": "ollama-native", "address": "http://h:1", "model": "m",
        "temperature": 0.2, "max_tokens": 16,
        "reasoning_effort": "low", "context_window": 4096
      },
      "security": {
        "sandbox_root": ".", "max_command_length": 100,
        "forbidden_patterns": ["rm -rf"], "approval_patterns": ["git push"]
      },
      "paging": {
        "page_lines": 100, "max_lines": 200, "capture_bytes": 8192,
        "retain_bytes": 16384, "retain_buffers": 2
      },
      "mcp_servers": [{"name": "s", "command": "c"}]
  })");

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 0);

  INFO(capture.text());
  REQUIRE(capture.text().find("not read by this build") == std::string::npos);
}

TEST_CASE("A misspelt paging field is refused", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(
      R"({"name":"a","model_binding":{"product": "ollama", "protocol": "ollama-native","address":"http://h:1","model":"m","context_window":8192},"paging":{"page_line":100}})"
  );

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 1);
}


TEST_CASE("An agent told it may ask itself is refused", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(R"({
    "name": "a", "delegates": ["a"],
    "model_binding": {"product": "ollama", "protocol": "ollama-native", "address": "http://h:1", "model": "m", "context_window": 8192}
  })");

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 1);
  REQUIRE(capture.text().find("delegates to itself") != std::string::npos);
}

TEST_CASE("The tools an agent has are printed, and all builtin is said out loud", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(
      R"({"name":"a","model_binding":{"product": "ollama", "protocol": "ollama-native","address":"http://h:1","model":"m","context_window":8192}})");

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 0);

  const std::string out = capture.text();
  REQUIRE(out.find("tools        all builtins and every tool the configured mcp servers serve "
                   "-- about ") != std::string::npos);
  REQUIRE(out.find("tokens of definitions on the wire") != std::string::npos);
}

TEST_CASE("A file this build cannot load exits 1", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(
      R"({"name":"a","model_binding":{"type":"ollama","model":"m","context_window":8192}})"
  );

  REQUIRE(RunCheckOf(config, workspace.root()) == 1);
}

TEST_CASE("A session naming an agent the file no longer has is reported", "[check]") {
  TempWorkspace workspace;
  const fs::path config = workspace.Write(
      R"({"name":"a","model_binding":{"product": "ollama", "protocol": "ollama-native","address":"http://h:1","model":"m","context_window":8192}})"
  );
  std::ofstream(workspace.root() / ".pu" / "session.json")
      << R"({"schema_version":)" << pu::kSessionSchemaVersion
      << R"(,"conversation":{"history":{"nodes":[],"leaf":""}},"session_spec":{"agent_name":"gone"}})";

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck(config.string(), workspace.root()) == 0);

  const std::string out = capture.text();
  REQUIRE(out.find("names  gone, which this file does not configure") != std::string::npos);
  REQUIRE(out.find("configured: a") != std::string::npos);
}

TEST_CASE("A check given no config finds the one beside the directory it was handed", "[check]") {
  TempWorkspace workspace;
  workspace.Write(
      R"({"name":"only","model_binding":{"product": "ollama", "protocol": "ollama-native","address":"http://h:1","model":"m","context_window":8192}})");

  CapturedStdout capture;
  REQUIRE(pu::cli::RunCheck("", workspace.root()) == 0);

  const std::string out = capture.text();
  REQUIRE(out.find("config  " + (workspace.root() / ".pu" / "agents.json").string()) !=
          std::string::npos);
  REQUIRE(out.find("workspace  " + workspace.root().string()) != std::string::npos);
  REQUIRE(out.find("agent      only") != std::string::npos);
}
