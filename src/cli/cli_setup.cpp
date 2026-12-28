// SPDX-License-Identifier: GPL-3.0-only

#include "cli/cli_setup.hpp"

#include "pu/config/agents.hpp"
#include "config/agent_setup.hpp"

#include "core/beast_http_client.hpp"
#include "core/platform.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/products/product.hpp"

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

std::optional<products::ProductId> ParseProductAnswer(const std::string& answer,
                                                   std::span<const products::Product> offered) {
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
  return products::ParseProductId(answer);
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

  const std::span<const products::Product> all = products::Products();
  if (all.empty()) {
    std::cerr << "No products are built into this binary.\n";
    return std::nullopt;
  }

  std::size_t widest = 0;
  for (const products::Product& product : all) widest = std::max(widest, product.name.size());

  std::cerr << "Which product?\n";
  for (std::size_t i = 0; i < all.size(); ++i) {
    std::cerr << "  " << (i + 1) << ") " << std::left << std::setw(static_cast<int>(widest))
              << all[i].name << std::right;
    if (all[i].routes.size() > 1) {
      std::cerr << "  ";
      for (std::size_t w = 0; w < all[i].routes.size(); ++w) {
        std::cerr << (w == 0 ? "" : ", ") << products::ProtocolName(all[i].routes[w].protocol);
      }
    }
    std::cerr << "\n";
  }
  std::cerr << "\n";

  const std::optional<std::string> product_answer = Ask("Product", std::string(all.front().name));
  if (!product_answer) return std::nullopt;
  const std::optional<products::ProductId> chosen =
      ParseProductAnswer(*product_answer, all);
  if (!chosen) {
    std::cerr << "Not a product: " << *product_answer << ". One of: " << products::ProductNames()
              << "\n";
    return std::nullopt;
  }

  config::SetupChoice choice;
  choice.product = *chosen;
  choice.protocol = products::DefaultRoute(choice.product).protocol;

  const products::Product& row = products::ProductForId(choice.product);
  std::cerr << "Which protocol for " << row.name << "?\n";
  std::vector<products::Protocol> offered;
  for (const products::RouteSpec& variant : row.routes) offered.push_back(variant.protocol);
  for (std::size_t w = 0; w < offered.size(); ++w) {
    std::cerr << "  " << (w + 1) << ") " << products::ProtocolName(offered[w]);
    const llm::ProtocolCapabilities& capabilities =
        llm::ProtocolSpecFor(offered[w]).capabilities;
    if (capabilities.image_input && capabilities.file_input) {
      std::cerr << "  (pictures and documents)";
    } else if (capabilities.image_input) {
      std::cerr << "  (pictures, no documents)";
    } else {
      std::cerr << "  (text only)";
    }
    std::cerr << "\n";
  }
  const std::optional<std::string> protocol_answer =
      Ask("Protocol", std::string(products::ProtocolName(choice.protocol)));
  if (!protocol_answer) return std::nullopt;
  const std::optional<products::Protocol> protocol = products::ParseProtocol(*protocol_answer);
  if (!protocol) {
    std::cerr << "Not a protocol: " << *protocol_answer << ". One of: " << products::ProtocolNamesList()
              << "\n";
    return std::nullopt;
  }
  if (!products::CarriesProtocol(choice.product, *protocol)) {
    std::cerr << "Product " << row.name << " does not support protocol "
              << products::ProtocolName(*protocol) << ". Supported protocols: ";
    for (const products::RouteSpec& route : row.routes) {
      if (&route != &row.routes.front()) std::cerr << ", ";
      std::cerr << products::ProtocolName(route.protocol);
    }
    std::cerr << "\n";
    return std::nullopt;
  }
  choice.protocol = *protocol;

  const std::optional<std::string> address = Ask("URL", products::DefaultAddressFor(choice.product, choice.protocol));
  if (!address) return std::nullopt;
  choice.address = *address;
  // The key belongs to the product and is read from the product's own variable,
  // so the wizard asks for no key and writes none.
  const std::string_view env_name = products::ApiKeyEnvFor(choice.product);
  if (products::RouteKeyRequired(choice.product, choice.protocol) &&
      !products::ApiKeyFromEnvironment(choice.product)) {
    std::cerr << "\n" << products::ProductName(choice.product) << " "
              << products::ProtocolName(choice.protocol) << " reads its key from " << env_name
              << ", which is not set.\nSet it and run setup again.\n\n";
    return std::nullopt;
  }

  products::ModelBinding probe;
  probe.product = choice.product;
  probe.protocol = choice.protocol;
  probe.address = choice.address.empty() ? products::DefaultAddressFor(choice.product, choice.protocol) : choice.address;
  probe.api_key = products::ApiKeyFromEnvironment(choice.product);

  std::vector<products::ModelEntry> listed;
  try {
    http::BeastHttpClient http;
    listed = llm::ListModels(probe, http);
  } catch (const std::exception& e) {
    std::cerr << "\nCould not list the models: " << e.what() << "\n";
    std::cerr << "Type a model id instead.\n\n";
  }

  if (!listed.empty()) {
    std::cerr << "\nWhat this product offers:\n";
    const std::size_t number_width = std::to_string(listed.size()).size();
    std::size_t id_width = 0;
    for (const products::ModelEntry& entry : listed) id_width = std::max(id_width, entry.id.size());

    for (std::size_t i = 0; i < listed.size(); ++i) {
      std::cerr << "  " << std::setw(static_cast<int>(number_width)) << (i + 1) << ") "
                << std::left << std::setw(static_cast<int>(id_width)) << listed[i].id
                << std::right << "  ";
      const std::string caps = products::CapabilityLine(listed[i].caps);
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
                << (listed.empty() ? "type the id your product knows it by.\n"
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

  const std::optional<int> listed_window = [&]() -> std::optional<int> {
    for (const products::ModelEntry& entry : listed) {
      if (entry.id == choice.model && entry.caps.max_input_tokens && *entry.caps.max_input_tokens > 0) {
        return *entry.caps.max_input_tokens;
      }
    }
    return std::nullopt;
  }();
  const std::string default_window = listed_window ? std::to_string(*listed_window) : "";
  for (;;) {
    const std::optional<std::string> window_answer = Ask("Context window", default_window);
    if (!window_answer) return std::nullopt;
    const std::string window_text = Trimmed(*window_answer);
    if (window_text.empty()) {
      if (listed_window) {
        choice.context_window = *listed_window;
        break;
      }
      std::cerr << "A context window is required: name one for the model.\n";
      continue;
    }
    int window_value = 0;
    try {
      std::size_t consumed = 0;
      window_value = std::stoi(window_text, &consumed);
      if (consumed != window_text.size() || window_value <= 0) throw std::invalid_argument("positive integer");
    } catch (const std::exception&) {
      std::cerr << "Not a positive context window: " << window_text << "\n";
      continue;
    }
    choice.context_window = window_value;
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
