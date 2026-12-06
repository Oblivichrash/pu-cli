// SPDX-License-Identifier: GPL-3.0-only

#include "pu/app/cli_setup.hpp"

#include "pu/config/agents.hpp"
#include "pu/config/agent_setup.hpp"
#include "pu/core/base.hpp"
#include "pu/core/beast_http_client.hpp"
#include "pu/core/platform.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/model/vendor.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace pu::cli {

namespace {

std::string Trimmed(const std::string& text) {
  const std::size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  const std::size_t last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

std::optional<std::string> Ask(const std::string& question, const std::string& fallback) {
  const auto [got_answer, answer] = platform::ReadLineWithDefault(question, fallback);
  if (!got_answer) return std::nullopt;
  const std::string trimmed = Trimmed(answer);
  return trimmed.empty() ? fallback : trimmed;
}

std::optional<model::VendorId> ParseVendorAnswer(const std::string& answer,
                                                   std::span<const model::Vendor> offered) {
  if (answer.empty()) return std::nullopt;
  bool digits = true;
  for (const char c : answer) {
    if (c < '0' || c > '9') {
      digits = false;
      break;
    }
  }
  if (digits && answer.size() <= 4) {
    const int index = std::stoi(answer);
    if (index >= 1 && static_cast<std::size_t>(index) <= offered.size()) {
      return offered[static_cast<std::size_t>(index) - 1].id;
    }
    return std::nullopt;
  }
  return model::ParseVendorId(answer);
}

}  // namespace

std::optional<config::SetupChoice> RunSetupWizard(const std::filesystem::path& workspace) {
  const std::filesystem::path target = workspace / ".pu" / "agents.json";
  std::error_code ec;
  if (std::filesystem::exists(target, ec)) {
    std::cerr << "A configuration is already there: " << target.string() << "\n";
    return std::nullopt;
  }

  std::cerr << "No agents.json here yet. Three questions and this workspace is ready.\n\n";

  const std::span<const model::Vendor> all = model::Vendors();
  if (all.empty()) {
    std::cerr << "No vendors are built into this binary.\n";
    return std::nullopt;
  }

  std::size_t widest = 0;
  for (const model::Vendor& vendor : all) widest = std::max(widest, vendor.name.size());

  std::cerr << "Which vendor?\n";
  for (std::size_t i = 0; i < all.size(); ++i) {
    std::cerr << "  " << (i + 1) << ") " << std::left << std::setw(static_cast<int>(widest))
              << all[i].name << std::right;
    if (all[i].routes.size() > 1) {
      std::cerr << "  ";
      for (std::size_t w = 0; w < all[i].routes.size(); ++w) {
        std::cerr << (w == 0 ? "" : ", ") << model::ProtocolName(all[i].routes[w].protocol);
      }
    }
    std::cerr << "\n";
  }
  std::cerr << "\n";

  const std::optional<std::string> vendor_answer = Ask("Vendor", std::string(all.front().name));
  if (!vendor_answer) return std::nullopt;
  const std::optional<model::VendorId> chosen =
      ParseVendorAnswer(*vendor_answer, all);
  if (!chosen) {
    std::cerr << "Not a vendor: " << *vendor_answer << ". One of: " << model::VendorNames()
              << "\n";
    return std::nullopt;
  }

  config::SetupChoice choice;
  choice.vendor = *chosen;
  choice.protocol = model::DefaultRoute(choice.vendor).protocol;

  const model::Vendor& row = model::VendorForId(choice.vendor);
  std::cerr << "Which protocol for " << row.name << "?\n";
  std::vector<model::Protocol> offered;
  for (const model::RouteSpec& variant : row.routes) offered.push_back(variant.protocol);
  for (const std::string_view name : model::ProtocolNames()) {
    const std::optional<model::Protocol> protocol = model::ParseProtocol(name);
    if (!protocol) continue;
    if (std::find(offered.begin(), offered.end(), *protocol) != offered.end()) continue;
    offered.push_back(*protocol);
  }
  for (std::size_t w = 0; w < offered.size(); ++w) {
    std::cerr << "  " << (w + 1) << ") " << model::ProtocolName(offered[w]);
    if (w >= row.routes.size()) std::cerr << "  (this product's row does not list it)";
    switch (model::RouteAttachments(choice.vendor, offered[w])) {
      case model::AttachmentFormat::kMessagesBlocks:
        std::cerr << "  (pictures and documents)";
        break;
      case model::AttachmentFormat::kNone:
        std::cerr << "  (text only)";
        break;
      default:
        std::cerr << "  (pictures, no documents)";
        break;
    }
    std::cerr << "\n";
  }
  const std::optional<std::string> protocol_answer =
      Ask("Protocol", std::string(model::ProtocolName(choice.protocol)));
  if (!protocol_answer) return std::nullopt;
  const std::optional<model::Protocol> protocol = model::ParseProtocol(*protocol_answer);
  if (!protocol) {
    std::cerr << "Not a protocol: " << *protocol_answer << ". One of: " << model::ProtocolNamesList()
              << "\n";
    return std::nullopt;
  }
  choice.protocol = *protocol;

  const std::optional<std::string> address = Ask("URL", model::DefaultAddressFor(choice.vendor, choice.protocol));
  if (!address) return std::nullopt;
  choice.address = *address;
  const std::string_view env_name = model::ApiKeyEnvFor(choice.vendor);
  const std::string hint = model::VendorKeyRequired(choice.vendor)
                               ? "API key (or leave blank to read " + std::string(env_name) + ")"
                               : "API key (optional; blank if the server has none, or leave "
                                 "blank to read " +
                                     std::string(env_name) + ")";
  const std::optional<std::string> key = Ask(hint, std::string());
  if (!key) return std::nullopt;
  choice.api_key = *key;

  model::Endpoint probe;
  probe.vendor = choice.vendor;
  probe.protocol = choice.protocol;
  probe.address = choice.address.empty() ? model::DefaultAddressFor(choice.vendor, choice.protocol) : choice.address;
  if (!choice.api_key.empty()) {
    probe.api_key = choice.api_key;
  } else {
    probe.api_key = model::ApiKeyFromEnvironment(choice.vendor);
  }

  std::vector<model::ModelEntry> listed;
  try {
    http::BeastHttpClient http;
    listed = llm::ListModels(probe, http);
  } catch (const std::exception& e) {
    std::cerr << "\nCould not list the models: " << e.what() << "\n";
    std::cerr << "Type a model id instead.\n\n";
  }

  if (!listed.empty()) {
    std::cerr << "\nWhat this vendor offers:\n";
    const std::size_t number_width = std::to_string(listed.size()).size();
    std::size_t id_width = 0;
    for (const model::ModelEntry& entry : listed) id_width = std::max(id_width, entry.id.size());

    for (std::size_t i = 0; i < listed.size(); ++i) {
      std::cerr << "  " << std::setw(static_cast<int>(number_width)) << (i + 1) << ") "
                << std::left << std::setw(static_cast<int>(id_width)) << listed[i].id
                << std::right << "  ";
      const std::string caps = llm::CapabilityLine(listed[i].caps);
      std::cerr << (caps.empty() ? std::string("(nothing stated)") : caps) << "\n";
      if (!listed[i].summary.empty()) std::cerr << "      " << listed[i].summary << "\n";
    }
    std::cerr << "\n";
  }

  const std::string question =
      listed.empty() ? std::string("Model id") : std::string("Model (number or id)");
  for (;;) {
    const std::optional<std::string> model_prompt = Ask(question, std::string());
    if (!model_prompt) return std::nullopt;
    const std::string& model_answer = *model_prompt;
    if (Trimmed(model_answer).empty()) {
      std::cerr << "A model is needed: "
                << (listed.empty() ? "type the id your vendor knows it by.\n"
                                   : "type its number, or its id.\n");
      continue;
    }
    bool digits = true;
    for (const char c : model_answer) {
      if (c < '0' || c > '9') {
        digits = false;
        break;
      }
    }
    if (digits && model_answer.size() <= 4) {
      const int index = std::stoi(model_answer);
      if (index >= 1 && static_cast<std::size_t>(index) <= listed.size()) {
        choice.model = listed[static_cast<std::size_t>(index) - 1].id;
        break;
      }
      if (!listed.empty()) {
        std::cerr << "No model numbered " << index << "; pick one from the list.\n";
        continue;
      }
    }
    choice.model = model_answer;
    break;
  }

  try {
    config::ValidateSetupChoice(choice);
  } catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return std::nullopt;
  }

  return choice;
}

}  // namespace pu::cli
