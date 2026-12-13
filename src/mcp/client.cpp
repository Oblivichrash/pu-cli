// SPDX-License-Identifier: GPL-3.0-only
#include "pu/mcp/client.hpp"

#include "pu/mcp/error.hpp"
#include <system_error>

#include "mcp/http_transport.hpp"
#include "pu/build_config.hpp"

#include "pu/core/json.hpp"
#include "mcp/stdio_transport.hpp"

#include <spdlog/spdlog.h>

#include <chrono>

namespace pu::mcp {

JsonRpcClient::JsonRpcClient(Transport& transport) : transport_(transport) {}

std::future<boost::json::value> JsonRpcClient::SendRequest(const std::string& method,
                                                           const boost::json::value& params) {
  int id = next_id_++;
  std::promise<boost::json::value> promise;
  auto future = promise.get_future();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_[id] = std::move(promise);
  }

  boost::json::value req = {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
  if (!params.is_null()) req.as_object()["params"] = params;

  if (!transport_.WriteLine(boost::json::serialize(req))) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = pending_.find(id);
    if (it != pending_.end()) {
      it->second.set_exception(std::make_exception_ptr(
          std::system_error{errc::not_connected, "the transport could not write the request"}));
      pending_.erase(it);
    }
  }
  return future;
}

void JsonRpcClient::OnMessage(const std::string& line) {
  try {
    auto j = boost::json::parse(line);
    if (json::HasKey(j, "id") && j.at("id").is_int64()) {
      int id = boost::json::value_to<int>(j.at("id"));
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = pending_.find(id);
      if (it != pending_.end()) {
        if (json::HasKey(j, "error")) {
          // The server refused in its own words: the identity is this build's, the words are
          // the server's, and neither is flattened into the other.
          it->second.set_exception(std::make_exception_ptr(std::system_error{
              errc::server_refused, json::UserFacingError(j.at("error"))}));
        } else {
          it->second.set_value(j);
        }
        pending_.erase(it);
      }
    }
  } catch (const std::exception& e) {
    spdlog::warn("JSON-RPC parse error: {}", e.what());
  }
}

struct McpClient::Impl {
  config::McpServerConfig config;
  std::unique_ptr<Transport> transport;
  std::unique_ptr<JsonRpcClient> rpc;
  bool connected = false;
  std::vector<ToolDefinition> cached_tools;
};

McpClient::McpClient(const config::McpServerConfig& config) : pimpl_(std::make_unique<Impl>()) {
  pimpl_->config = config;
}

McpClient::~McpClient() { Disconnect(); }

bool McpClient::Connect() {
  if (pimpl_->connected) return true;

  if (!pimpl_->config.url.empty()) {
    pimpl_->transport = std::make_unique<HttpTransport>(pimpl_->config.url, pimpl_->config.headers);
    spdlog::debug("MCP connecting via HTTP: {} ({})", pimpl_->config.name, pimpl_->config.url);
  } else {
    pimpl_->transport =
        std::make_unique<StdioTransport>(pimpl_->config.command, pimpl_->config.args);
    spdlog::debug("MCP connecting via stdio: {}", pimpl_->config.name);
  }

  if (!pimpl_->transport->Start([this](const std::string& line) {
        if (pimpl_->rpc) pimpl_->rpc->OnMessage(line);
      })) {
    spdlog::error("MCP transport start failed for '{}'", pimpl_->config.name);
    return false;
  }

  pimpl_->rpc = std::make_unique<JsonRpcClient>(*pimpl_->transport);
  if (!Handshake()) {
    spdlog::error("MCP handshake failed for '{}'", pimpl_->config.name);
    Disconnect();
    return false;
  }

  pimpl_->connected = true;
  spdlog::info("MCP client connected: {}", pimpl_->config.name);
  return true;
}

void McpClient::Disconnect() {
  if (pimpl_->transport) {
    pimpl_->transport->Stop();
    pimpl_->transport.reset();
  }
  pimpl_->rpc.reset();
  pimpl_->connected = false;
  pimpl_->cached_tools.clear();
}

bool McpClient::Handshake() {
  boost::json::value init_params = {{"protocolVersion", std::string(kMcpProtocolVersion)},
                                    {"clientInfo", {{"name", "pu-cli"}, {"version", PU_VERSION}}},
                                    {"capabilities", {{"tools", true}}}};
  try {
    auto resp = SendRequest("initialize", init_params);
    if (!json::HasKey(resp, "result")) return false;
    pimpl_->transport->WriteLine(
        boost::json::serialize(boost::json::value{{"jsonrpc", "2.0"}, {"method", "initialized"}}));
    return true;
  } catch (const std::exception& e) {
    spdlog::error("Handshake error: {}", e.what());
    return false;
  }
}

boost::json::value McpClient::SendRequest(const std::string& method,
                                          const boost::json::value& params, int timeout_ms) {
  if (!pimpl_->rpc) {
    throw std::system_error{errc::not_connected, "the MCP client is not connected"};
  }
  const int budget_ms = timeout_ms > 0 ? timeout_ms : pimpl_->config.timeout_ms;
  auto future = pimpl_->rpc->SendRequest(method, params);
  auto status = future.wait_for(std::chrono::milliseconds(budget_ms));
  if (status == std::future_status::timeout) {
    throw std::system_error{errc::request_timeout, "the MCP server did not answer in time"};
  }
  return future.get();
}

std::vector<ToolDefinition> McpClient::ListTools() {
  if (!pimpl_->connected) {
    spdlog::warn("Cannot list tools: client not connected");
    return {};
  }
  if (!pimpl_->cached_tools.empty()) return pimpl_->cached_tools;

  auto resp = SendRequest("tools/list", {});
  if (json::HasKey(resp, "result") && json::HasKey(resp.at("result"), "tools")) {
    std::vector<ToolDefinition> defs;
    for (const auto& t : resp.at("result").at("tools").as_array()) {
      ToolDefinition def;
      def.name = json::ValueOrDefault<std::string>(t, "name", "");
      def.description = json::ValueOrDefault<std::string>(t, "description", "");
      def.parameters = json::HasKey(t, "inputSchema") ? t.at("inputSchema")
                                                      : boost::json::value(boost::json::object{});
      defs.push_back(def);
    }
    pimpl_->cached_tools = defs;
    return defs;
  }
  throw std::system_error{errc::malformed_reply,
                          "MCP server '" + pimpl_->config.name +
                              "' answered tools/list without a tool list"};
}

std::string McpClient::CallTool(const std::string& name, const boost::json::value& arguments) {
  if (!pimpl_->connected) {
    return "Error: MCP client not connected";
  }
  try {
    boost::json::value params = {{"name", name}, {"arguments", arguments}};
    auto resp = SendRequest("tools/call", params);
    if (json::HasKey(resp, "result") && json::HasKey(resp.at("result"), "content")) {
      std::string output;
      for (const auto& item : resp.at("result").at("content").as_array()) {
        if (json::HasKey(item, "type") && item.at("type") == "text") {
          output += json::ValueOrDefault<std::string>(item, "text", "") + "\n";
        }
      }
      if (!output.empty()) return output;
      return boost::json::serialize(resp.at("result"));
    }
    return boost::json::serialize(resp);
  } catch (const std::exception& e) {
    spdlog::error("CallTool failed: {}", e.what());
    return std::string("MCP call error: ") + e.what();
  }
}

bool McpClient::IsConnected() const { return pimpl_->connected; }

const std::string& McpClient::ServerName() const { return pimpl_->config.name; }


std::shared_ptr<McpClient> ConnectMcpServer(const config::McpServerConfig& config) {
  auto client = std::make_shared<McpClient>(config);
  if (client->Connect()) return client;

  spdlog::warn("MCP server '{}' connection failed", config.name);
  return nullptr;
}

std::vector<std::shared_ptr<McpClient>> ConnectMcpServers(
    const std::vector<config::McpServerConfig>& configs) {
  std::vector<std::shared_ptr<McpClient>> clients;
  clients.reserve(configs.size());

  for (const auto& config : configs) {
    if (auto client = ConnectMcpServer(config)) clients.push_back(std::move(client));
  }
  return clients;
}

void DisconnectMcpServers(std::vector<std::shared_ptr<McpClient>>& clients) {
  for (auto& client : clients) {
    if (client) client->Disconnect();
  }
  clients.clear();
}


}  // namespace pu::mcp
