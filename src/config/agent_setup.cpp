// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/agent_setup.hpp"

#include "pu/core/base.hpp"
#include "pu/model/vendor.hpp"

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
    throw GenericError("an agent needs a name: it is what the session records as the one in use");
  }

  const std::string model = Trimmed(choice.model);
  if (model.empty()) {
    throw GenericError("an endpoint needs a model: run the listing and pick one, or type its id");
  }

  const std::string_view env_name = model::ApiKeyEnvFor(choice.vendor);
  if (Trimmed(choice.api_key).empty() && model::VendorKeyRequired(choice.vendor) &&
      !model::ApiKeyFromEnvironment(choice.vendor)) {
    throw GenericError(std::string("this vendor reads a key from ") + std::string(env_name) +
                       "; enter one here or set that variable");
  }
}

std::string RenderSetupConfig(const SetupChoice& choice) {
  json::object endpoint;
  endpoint["vendor"] = std::string(model::VendorName(choice.vendor));
  endpoint["protocol"] = std::string(model::ProtocolName(choice.protocol));
  if (!Trimmed(choice.address).empty()) endpoint["address"] = Trimmed(choice.address);
  endpoint["model"] = Trimmed(choice.model);
  if (!Trimmed(choice.api_key).empty()) endpoint["api_key"] = Trimmed(choice.api_key);

  json::object root;
  root["name"] = Trimmed(choice.agent_name);
  root["endpoint"] = std::move(endpoint);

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
    throw GenericError("a configuration is already there: " + path.string());
  }
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    throw GenericError("could not create " + dir.string() + ": " + ec.message());
  }

  const std::string text = RenderSetupConfig(choice);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    throw GenericError("could not write " + path.string());
  }
  out << text;
  out.close();
  if (!out) {
    throw GenericError("could not write " + path.string());
  }
  return path.string();
}

}  // namespace pu::config
