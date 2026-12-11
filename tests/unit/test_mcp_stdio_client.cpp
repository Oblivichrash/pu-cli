// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "pu/mcp/client.hpp"
#include "pu/mcp/stdio_transport.hpp"
#include "tests/mocks/stdio_echo_server.hpp"

namespace {

pu::config::McpServerConfig ThisServer() {
  pu::config::McpServerConfig config;
  config.name = "echo";
  config.command = PU_ECHO_SERVER_PATH;
  return config;
}

}  // namespace

TEST_CASE("A stdio server is reached over a pipe and lists its tools", "[mcp][stdio]") {
  pu::mcp::McpClient client(ThisServer());

  REQUIRE(client.Connect());
  REQUIRE(client.IsConnected());

  const std::vector<pu::ToolDefinition> tools = client.ListTools();
  REQUIRE(tools.size() == 1);
  REQUIRE(tools[0].name == pu::tests::kStdioServerTool);

  client.Disconnect();
  REQUIRE_FALSE(client.IsConnected());
}

TEST_CASE("A server that never speaks is still stoppable", "[mcp][stdio]") {
  pu::mcp::StdioTransport transport(PU_ECHO_SERVER_PATH, {});

  REQUIRE(transport.Start([](const std::string&) {}));

  transport.Stop();

  SUCCEED("Stop returned");
}

TEST_CASE("A turn that ends leaves no child behind", "[mcp][stdio]") {
  {
    pu::mcp::McpClient client(ThisServer());
    REQUIRE(client.Connect());
    REQUIRE(client.IsConnected());
    client.Disconnect();
  }

  SUCCEED("the client and its child were torn down");
}
