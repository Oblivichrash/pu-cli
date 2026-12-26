// SPDX-License-Identifier: GPL-3.0-only

#include "config/os_reason.hpp"
#include "pu/config/error.hpp"
#include "core/error.hpp"
#include <system_error>
#include "config/agent_setup.hpp"
#include "pu/core/json.hpp"


#include "pu/products/product.hpp"

#include <boost/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace pu::config {

namespace {

namespace json = pu::json;

std::string Trimmed(const std::string& text) {
  const std::size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  const std::size_t last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

}  // namespace

void ValidateSetupChoice(const SetupChoice& choice) {
  const std::string agent = Trimmed(choice.agent_name);
  if (agent.empty()) {
    throw std::system_error{config::errc::invalid_config, "an agent needs a name: it is what the session records as the one in use"};
  }

  const std::string model = Trimmed(choice.model);
  if (model.empty()) {
    throw std::system_error{config::errc::invalid_config, "a model binding needs a model: run the listing and pick one, or type its id"};
  }

  if (choice.context_window && *choice.context_window <= 0) {
    throw std::system_error{config::errc::invalid_config, "context_window must be positive"};
  }

  const std::string_view env_name = products::ApiKeyEnvFor(choice.product);
  if (products::RouteKeyRequired(choice.product, choice.protocol) &&
      !products::ApiKeyFromEnvironment(choice.product)) {
    throw std::system_error{config::errc::invalid_config,
                           std::string(products::ProductName(choice.product)) + " " +
                               std::string(products::ProtocolName(choice.protocol)) +
                               " reads its key from " + std::string(env_name) +
                               "; set that variable and run setup again"};
  }
}

std::string RenderSetupConfig(const SetupChoice& choice) {
  json::object endpoint;
  endpoint["product"] = std::string(products::ProductName(choice.product));
  endpoint["protocol"] = std::string(products::ProtocolName(choice.protocol));
  if (!Trimmed(choice.address).empty()) endpoint["address"] = Trimmed(choice.address);
  endpoint["model"] = Trimmed(choice.model);
  endpoint["context_window"] = choice.context_window.value_or(kDefaultContextWindow);

  json::object root;
  root["name"] = Trimmed(choice.agent_name);
  root["model_binding"] = std::move(endpoint);

  std::string text = boost::json::serialize(root);
  text += '\n';
  return text;
}

std::string WriteSetupConfig(const SetupChoice& choice, const std::string& workspace) {
  ValidateSetupChoice(choice);

  const std::filesystem::path dir = std::filesystem::path(workspace) / ".pu";
  const std::filesystem::path path = dir / "agents.json";

  std::error_code ec;
  if (std::filesystem::exists(path, ec)) {
    throw std::system_error{config::errc::invalid_config, "a configuration is already there: " + path.string()};
  }
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    throw std::system_error{config::errc::invalid_config, "could not create " + dir.string() + ": " + ec.message()};
  }

  const std::string text = RenderSetupConfig(choice);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    throw std::system_error{config::errc::invalid_config,
                            "could not write " + path.string() + OsReason()};
  }
  out << text;
  out.close();
  if (!out) {
    throw std::system_error{config::errc::invalid_config,
                            "could not write " + path.string() + OsReason()};
  }
  return path.string();
}

}  // namespace pu::config
