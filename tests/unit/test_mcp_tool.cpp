// SPDX-License-Identifier: GPL-3.0-only
#include "pu/runtime/mcp_tool.hpp"

#include <catch2/catch_test_macros.hpp>
#include <boost/json.hpp>

#include <string>

using namespace pu;
using namespace pu::runtime;
using namespace pu::agent_tools;

namespace {

class StubMcpClient : public pu::mcp::McpClient {
 public:
  StubMcpClient() : McpClient(pu::config::McpServerConfig{}) {}

  std::string CallTool(const std::string& /*name*/,
                       const boost::json::value& /*arguments*/) override {
    return canned_response_;
  }

  bool IsConnected() const override { return connected_; }

  void SetResponse(const std::string& r) { canned_response_ = r; }
  void SetConnected(bool c) { connected_ = c; }

 private:
  std::string canned_response_;
  bool connected_ = true;
};

}  // namespace

TEST_CASE("McpTool wraps successful raw output into JSON schema", "[mcp_tool]") {
  auto client = std::make_shared<StubMcpClient>();
  client->SetResponse("Hello from MCP server");

  ToolDefinition def;
  def.name = "read_file";
  def.description = "Reads a file";
  def.parameters = boost::json::parse(R"({"type":"object"})");

  McpTool tool(client, def, "files");

  boost::json::value args = boost::json::object{};
  pu::ToolContext ctx;
  std::string result = tool.Execute(args, ctx);

  auto j = boost::json::parse(result);
  REQUIRE(j.at("success") == true);
  REQUIRE(j.at("output") == "Hello from MCP server");
  REQUIRE(j.at("blocked") == false);
  REQUIRE(j.at("error") == "");
  REQUIRE(j.at("exit_code") == 0);
}

TEST_CASE("McpTool wraps Error:-prefixed output as failure JSON", "[mcp_tool]") {
  auto client = std::make_shared<StubMcpClient>();
  client->SetResponse("Error: something went wrong");

  ToolDefinition def;
  def.name = "bad_tool";
  def.description = "A tool that fails";
  def.parameters = boost::json::object{};

  McpTool tool(client, def, "mcp");

  boost::json::value args = boost::json::object{};
  pu::ToolContext ctx;
  std::string result = tool.Execute(args, ctx);

  auto j = boost::json::parse(result);
  REQUIRE(j.at("success") == false);
  REQUIRE(j.at("output") == "Error: something went wrong");
  REQUIRE(j.at("error") == "Error: something went wrong");
  REQUIRE(j.at("exit_code") == 1);
}

TEST_CASE("McpTool wraps MCP error: output as error", "[mcp_tool]") {
  auto client = std::make_shared<StubMcpClient>();
  client->SetResponse("MCP error: timeout");

  ToolDefinition def;
  def.name = "slow_tool";
  def.description = "A slow tool";
  def.parameters = boost::json::object{};

  McpTool tool(client, def, "mcp");

  boost::json::value args = boost::json::object{};
  pu::ToolContext ctx;
  std::string result = tool.Execute(args, ctx);

  auto j = boost::json::parse(result);
  REQUIRE(j.at("success") == false);
  REQUIRE(j.at("error") == "MCP error: timeout");
  REQUIRE(j.at("exit_code") == 1);
}

TEST_CASE("McpTool wraps MCP call error: output as error", "[mcp_tool]") {
  auto client = std::make_shared<StubMcpClient>();
  client->SetResponse("MCP call error: connection refused");

  ToolDefinition def;
  def.name = "broken_tool";
  def.description = "Broken tool";
  def.parameters = boost::json::object{};

  McpTool tool(client, def, "mcp");

  boost::json::value args = boost::json::object{};
  pu::ToolContext ctx;
  std::string result = tool.Execute(args, ctx);

  auto j = boost::json::parse(result);
  REQUIRE(j.at("success") == false);
  REQUIRE(j.at("error") == "MCP call error: connection refused");
  REQUIRE(j.at("exit_code") == 1);
}

TEST_CASE("An McpTool keeps its client alive after the caller drops it", "[mcp_tool]") {
  ToolDefinition def;
  def.name = "test";
  def.description = "test";
  def.parameters = boost::json::object{};

  std::unique_ptr<McpTool> tool;
  {
    auto client = std::make_shared<StubMcpClient>();
    client->SetResponse("still here");
    tool = std::make_unique<McpTool>(client, def, "mcp");
  }

  boost::json::value args = boost::json::object{};
  pu::ToolContext ctx;
  auto j = boost::json::parse(tool->Execute(args, ctx));

  REQUIRE(j.at("success") == true);
  REQUIRE(j.at("output") == "still here");
}

TEST_CASE("McpTool returns error JSON when client is not connected", "[mcp_tool]") {
  auto client = std::make_shared<StubMcpClient>();
  client->SetConnected(false);

  ToolDefinition def;
  def.name = "test";
  def.description = "test";
  def.parameters = boost::json::object{};

  McpTool tool(client, def, "mcp");

  boost::json::value args = boost::json::object{};
  pu::ToolContext ctx;
  std::string result = tool.Execute(args, ctx);

  auto j = boost::json::parse(result);
  REQUIRE(j.at("success") == false);
  REQUIRE(j.at("error") == "MCP client is not connected");
  REQUIRE(j.at("exit_code") == -1);
}
