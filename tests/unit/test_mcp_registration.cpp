// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <boost/beast.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <string>

#include "pu/core/json.hpp"
#include "pu/tools/toolbox.hpp"
#include "tests/mocks/serve_harness.hpp"

namespace beast = boost::beast;
namespace http = beast::http;

using namespace pu::tests;

namespace {

http::response<http::string_body> Answer(std::string body) {
  http::response<http::string_body> res;
  res.result(http::status::ok);
  res.set(http::field::content_type, "application/json");
  res.body() = std::move(body);
  res.prepare_payload();
  return res;
}

class McpToolServer {
 public:
  explicit McpToolServer(std::string tool_name, bool sse_tools_list = false)
      : tool_name_(std::move(tool_name)), sse_tools_list_(sse_tools_list) {}

  http::response<http::string_body> operator()(const http::request<http::string_body>& req) {
    for (const auto& field : req) {
      if (field.name_string() == "Mcp-Session-Id") session_seen_ = std::string(field.value());
      if (field.name_string() == "MCP-Protocol-Version")
        version_seen_ = std::string(field.value());
    }

    const auto body = boost::json::parse(req.body());
    if (!pu::json::HasKey(body, "id")) return Answer("");

    const int id = boost::json::value_to<int>(body.at("id"));
    const std::string method = boost::json::value_to<std::string>(body.at("method"));

    boost::json::object reply = {{"jsonrpc", "2.0"}, {"id", id}};
    if (method == "initialize") {
      reply["result"] = {{"protocolVersion", "2024-11-05"}};
    } else if (method == "tools/list") {
      reply["result"] = {{"tools", boost::json::array{boost::json::value{
                                      {"name", tool_name_},
                                      {"description", "A tool served over MCP"},
                                      {"inputSchema", {{"type", "object"}}}}}}};
    } else if (method == "tools/call") {
      reply["result"] = {
          {"content", boost::json::array{boost::json::value{{"type", "text"}, {"text", "served"}}}}};
    } else {
      reply["error"] = {{"code", -32601}, {"message", "no such method"}};
    }

    std::string payload = boost::json::serialize(reply);
    if (method == "tools/list" && sse_tools_list_) payload = "data: " + payload + "\n\n";

    http::response<http::string_body> res = Answer(std::move(payload));
    if (method == "initialize") res.set("Mcp-Session-Id", "s-1");
    if (method == "tools/list" && sse_tools_list_)
      res.set(http::field::content_type, "text/event-stream");
    return res;
  }

  FakeHttpServer::Responder ToResponder() {
    return [this](const http::request<http::string_body>& req) { return (*this)(req); };
  }

  const std::string& SessionHeaderSeen() const { return session_seen_; }
  const std::string& VersionHeaderSeen() const { return version_seen_; }

 private:
  std::string tool_name_;
  bool sse_tools_list_ = false;
  std::string session_seen_;
  std::string version_seen_;
};

bool Offers(const pu::Toolbox& toolbox, const std::string& name) {
  const auto names = toolbox.ToolNames();
  return std::find(names.begin(), names.end(), name) != names.end();
}

std::string McpUrl(int port) { return "http://127.0.0.1:" + std::to_string(port) + "/mcp"; }

}  // namespace

TEST_CASE("A tool from a configured MCP server reaches the toolbox", "[mcp][runtime]") {
  McpToolServer mcp("search");
  FakeHttpServer mcp_http(mcp.ToResponder());

  ServeHarness harness("ollama", 0, ServeHarness::McpServer{"files", McpUrl(mcp_http.Port())});

  REQUIRE(Offers(harness.RuntimeRef().Tools(), "mcp_files_search"));
  REQUIRE(Offers(harness.RuntimeRef().Tools(), "execute_bash"));
}

TEST_CASE("An agent's tools list is what it is given, and an empty one is every builtin",
          "[mcp][runtime][tools]") {
  {
    ServeHarness harness("ollama");
    REQUIRE(Offers(harness.RuntimeRef().Tools(), "execute_bash"));
    REQUIRE(Offers(harness.RuntimeRef().Tools(), "write_file"));
    REQUIRE(Offers(harness.RuntimeRef().Tools(), "ask_dir"));
  }
  {
    ServeHarness harness("ollama", 0, std::nullopt, {"bash"});
    REQUIRE(Offers(harness.RuntimeRef().Tools(), "execute_bash"));
    REQUIRE_FALSE(Offers(harness.RuntimeRef().Tools(), "write_file"));
    REQUIRE_FALSE(Offers(harness.RuntimeRef().Tools(), "ask_dir"));
  }
  {
    McpToolServer mcp("search");
    FakeHttpServer mcp_http(mcp.ToResponder());
    ServeHarness harness("ollama", 0, ServeHarness::McpServer{"files", McpUrl(mcp_http.Port())},
                         {"write_file"});
    REQUIRE(Offers(harness.RuntimeRef().Tools(), "write_file"));
    REQUIRE_FALSE(Offers(harness.RuntimeRef().Tools(), "execute_bash"));
    REQUIRE_FALSE(Offers(harness.RuntimeRef().Tools(), "mcp_files_search"));
  }
  {
    McpToolServer mcp("search");
    FakeHttpServer mcp_http(mcp.ToResponder());
    ServeHarness harness("ollama", 0, ServeHarness::McpServer{"files", McpUrl(mcp_http.Port())},
                         {"mcp.files"});
    REQUIRE(Offers(harness.RuntimeRef().Tools(), "mcp_files_search"));
    REQUIRE_FALSE(Offers(harness.RuntimeRef().Tools(), "execute_bash"));
  }
  {
    McpToolServer mcp("search");
    FakeHttpServer mcp_http(mcp.ToResponder());
    ServeHarness harness("ollama", 0, ServeHarness::McpServer{"files", McpUrl(mcp_http.Port())},
                         {"mcp.files.search"});
    REQUIRE(Offers(harness.RuntimeRef().Tools(), "mcp_files_search"));
    REQUIRE_FALSE(Offers(harness.RuntimeRef().Tools(), "write_file"));
  }
  {
    McpToolServer mcp("search");
    FakeHttpServer mcp_http(mcp.ToResponder());
    ServeHarness harness("ollama", 0, ServeHarness::McpServer{"files", McpUrl(mcp_http.Port())},
                         {"mcp.other"});
    REQUIRE_FALSE(Offers(harness.RuntimeRef().Tools(), "mcp_files_search"));
  }
}

TEST_CASE("An http mcp server's session rides every request that follows initialize",
          "[mcp][runtime]") {
  McpToolServer mcp("search");
  FakeHttpServer mcp_http(mcp.ToResponder());

  ServeHarness harness("ollama", 0, ServeHarness::McpServer{"files", McpUrl(mcp_http.Port())});
  REQUIRE(Offers(harness.RuntimeRef().Tools(), "mcp_files_search"));

  REQUIRE(mcp.SessionHeaderSeen() == "s-1");
  REQUIRE(mcp.VersionHeaderSeen() == "2025-06-18");
}

TEST_CASE("A tools list that arrives as an event stream reads the same", "[mcp][runtime]") {
  McpToolServer mcp("search", /*sse_tools_list=*/true);
  FakeHttpServer mcp_http(mcp.ToResponder());

  ServeHarness harness("ollama", 0, ServeHarness::McpServer{"files", McpUrl(mcp_http.Port())});
  REQUIRE(Offers(harness.RuntimeRef().Tools(), "mcp_files_search"));
  REQUIRE(mcp.SessionHeaderSeen() == "s-1");
}

TEST_CASE("A rebuilt toolbox does not keep a tool from a server that is gone", "[mcp][runtime]") {
  constexpr int kGoneServerBudgetMs = 250;

  int mcp_port = 0;
  {
    McpToolServer mcp("temporary");
    FakeHttpServer mcp_http(mcp.ToResponder());
    mcp_port = mcp_http.Port();

    ServeHarness harness("ollama", 0, ServeHarness::McpServer{"files", McpUrl(mcp_port), 0});
    REQUIRE(Offers(harness.RuntimeRef().Tools(), "mcp_files_temporary"));
  }

  ServeHarness harness("ollama", 0,
                       ServeHarness::McpServer{"files", McpUrl(mcp_port), kGoneServerBudgetMs});
  REQUIRE_FALSE(Offers(harness.RuntimeRef().Tools(), "mcp_files_temporary"));
}
