// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/error.hpp"
#include <system_error>
#include "pu/products/model_binding.hpp"

#include "pu/core/json.hpp"

#include "pu/products/product.hpp"


#include <memory>
#include <utility>

namespace pu::products {

namespace {

ProductId ReadProduct(const boost::json::value& j) {
  const std::string name = json::ValueOrDefault<std::string>(j, "product", "");
  if (name.empty()) throw std::system_error{config::errc::invalid_config, "Missing product in endpoint: name one of " + ProductNames()};
  const std::optional<ProductId> parsed = ParseProductId(name);
  if (!parsed) throw std::system_error{config::errc::invalid_config, "Unknown product: " + name};
  return *parsed;
}

Protocol ReadProtocol(const boost::json::value& j) {
  const std::string name = json::ValueOrDefault<std::string>(j, "protocol", "");
  if (name.empty()) {
    throw std::system_error{config::errc::invalid_config, "Missing protocol in model_binding; name one of " +
                       std::string(ProtocolNamesList())};
  }
  const std::optional<Protocol> parsed = ParseProtocol(name);
  if (!parsed) {
    throw std::system_error{config::errc::invalid_config, "Unknown protocol: " + name + "; name one of " +
                       std::string(ProtocolNamesList())};
  }
  return *parsed;
}

void ReadReasoning(ModelBinding& cfg, const boost::json::value& j) {
  const ReasoningControl control = cfg.Route().reasoning_control;
  if (json::HasKey(j, "reasoning_effort")) {
    if (control != ReasoningControl::kEffort) {
      throw std::system_error{config::errc::invalid_config,
                              "'reasoning_effort' does not belong to " +
                                  std::string(ProductName(cfg.product)) + " " +
                                  std::string(ProtocolName(cfg.protocol))};
    }
    const boost::json::value& raw = j.at("reasoning_effort");
    if (!raw.is_string()) {
      throw std::system_error{config::errc::invalid_config,
                              "'reasoning_effort' must be a string"};
    }
    const std::string name = boost::json::value_to<std::string>(raw);
    if (name == "auto") {
      cfg.reasoning.effort.reset();
    } else {
      const std::optional<ReasoningEffort> effort = ParseReasoningEffort(name);
      if (!effort) {
        throw std::system_error{config::errc::invalid_config,
                                "Unknown reasoning effort '" + name + "'"};
      }
      cfg.reasoning.effort = effort;
    }
  }

  if (json::HasKey(j, "reasoning_budget")) {
    if (control != ReasoningControl::kBudget) {
      throw std::system_error{config::errc::invalid_config,
                              "'reasoning_budget' does not belong to " +
                                  std::string(ProductName(cfg.product)) + " " +
                                  std::string(ProtocolName(cfg.protocol))};
    }
    const boost::json::value& raw = j.at("reasoning_budget");
    if (!raw.is_int64() || raw.as_int64() <= 0) {
      throw std::system_error{config::errc::invalid_config,
                              "'reasoning_budget' must be a positive whole number of tokens"};
    }
    cfg.reasoning.budget_tokens = static_cast<int>(raw.as_int64());
  }
}

}  // namespace

void ReadModelBindingFields(ModelBinding& cfg, const boost::json::value& j) {
  cfg.product = ReadProduct(j);
  cfg.protocol = ReadProtocol(j);
  cfg.address = json::ValueOrDefault<std::string>(j, "address", "");
  cfg.model = json::ValueOrDefault<std::string>(j, "model", "");
  if (json::HasKey(j, "api_key")) {
    throw std::system_error{config::errc::invalid_config, "'endpoint.api_key' is not read: the key is the product's own variable, " +
                               std::string(ApiKeyEnvFor(cfg.product))};
  }
  if (json::HasKey(j, "temperature")) {
    const auto& raw = j.at("temperature");
    if (!raw.is_double() && !raw.is_int64() && !raw.is_uint64()) {
      throw std::system_error{config::errc::invalid_config, "'temperature' must be a number"};
    }
    cfg.temperature = static_cast<float>(raw.is_double() ? raw.as_double() : (raw.is_int64() ? static_cast<double>(raw.as_int64()) : static_cast<double>(raw.as_uint64())));
  }
  if (json::HasKey(j, "max_tokens")) {
    const auto& raw = j.at("max_tokens");
    if (!raw.is_int64() || raw.as_int64() <= 0) {
      throw std::system_error{config::errc::invalid_config, "'max_tokens' must be a positive whole number"};
    }
    cfg.max_tokens = static_cast<int>(raw.as_int64());
  }
  if (json::HasKey(j, "top_p")) {
    const auto& raw = j.at("top_p");
    if (!raw.is_double() && !raw.is_int64() && !raw.is_uint64()) {
      throw std::system_error{config::errc::invalid_config, "'top_p' must be a number"};
    }
    cfg.top_p = static_cast<float>(raw.is_double() ? raw.as_double() : (raw.is_int64() ? static_cast<double>(raw.as_int64()) : static_cast<double>(raw.as_uint64())));
  }
  if (json::HasKey(j, "frequency_penalty")) {
    const auto& raw = j.at("frequency_penalty");
    if (!raw.is_double() && !raw.is_int64() && !raw.is_uint64()) {
      throw std::system_error{config::errc::invalid_config, "'frequency_penalty' must be a number"};
    }
    cfg.frequency_penalty = static_cast<float>(raw.is_double() ? raw.as_double() : (raw.is_int64() ? static_cast<double>(raw.as_int64()) : static_cast<double>(raw.as_uint64())));
  }
  if (json::HasKey(j, "presence_penalty")) {
    const auto& raw = j.at("presence_penalty");
    if (!raw.is_double() && !raw.is_int64() && !raw.is_uint64()) {
      throw std::system_error{config::errc::invalid_config, "'presence_penalty' must be a number"};
    }
    cfg.presence_penalty = static_cast<float>(raw.is_double() ? raw.as_double() : (raw.is_int64() ? static_cast<double>(raw.as_int64()) : static_cast<double>(raw.as_uint64())));
  }
  if (json::HasKey(j, "seed")) {
    const auto& raw = j.at("seed");
    if (!raw.is_int64()) {
      throw std::system_error{config::errc::invalid_config, "'seed' must be a whole number"};
    }
    cfg.seed = static_cast<int>(raw.as_int64());
  }
  if (json::HasKey(j, "top_k")) {
    const auto& raw = j.at("top_k");
    if (!raw.is_int64() || raw.as_int64() <= 0) {
      throw std::system_error{config::errc::invalid_config, "'top_k' must be a positive whole number"};
    }
    cfg.top_k = static_cast<int>(raw.as_int64());
  }
  cfg.stop = json::StringArrayOrEmpty(j, "stop");
  if (json::HasKey(j, "response_schema")) cfg.response_schema = j.at("response_schema");
  if (!json::HasKey(j, "context_window")) {
    throw std::system_error{config::errc::invalid_config,
                            "Missing context_window in model_binding; set one for the model"};
  }
  {
    const auto& raw = j.at("context_window");
    if (!raw.is_int64() || raw.as_int64() <= 0) {
      throw std::system_error{config::errc::invalid_config, "'context_window' must be a positive whole number"};
    }
    cfg.context_window = static_cast<int>(raw.as_int64());
  }
  if (json::HasKey(j, "speech_address")) {
    const auto& raw = j.at("speech_address");
    if (!raw.is_string()) {
      throw std::system_error{config::errc::invalid_config, "'speech_address' must be a string"};
    }
    cfg.speech_address = boost::json::value_to<std::string>(raw);
  }
  if (json::HasKey(j, "speech_voice")) {
    const auto& raw = j.at("speech_voice");
    if (!raw.is_string()) {
      throw std::system_error{config::errc::invalid_config, "'speech_voice' must be a string"};
    }
    cfg.speech_voice = boost::json::value_to<std::string>(raw);
  }
  ReadReasoning(cfg, j);

  for (const auto& [key, value] : j.as_object()) {
    (void)value;
    if (key == "system_prompt") {
      throw std::system_error{config::errc::invalid_config,
                              "'system_prompt' belongs at the agent level, not inside model_binding"};
    }
    if (key == "product" || key == "protocol" || key == "address" || key == "model" ||
        key == "temperature" || key == "max_tokens" || key == "top_p" ||
        key == "frequency_penalty" || key == "presence_penalty" ||
        key == "seed" || key == "top_k" || key == "stop" || key == "response_schema" ||
        key == "context_window" || key == "reasoning_effort" ||
        key == "reasoning_budget" || key.rfind("speech_", 0) == 0) {
      continue;
    }
    throw std::system_error{config::errc::invalid_config,
                            "'endpoint." + std::string(key) + "' is not read by this build"};
  }
}

ModelBinding ReadModelBinding(const boost::json::value& j) {
  ModelBinding cfg;
  ReadModelBindingFields(cfg, j);
  return cfg;
}

const Product& ProductForConfig(const ModelBinding& cfg) {
  if (cfg.address.empty()) {
    throw std::system_error{config::errc::invalid_config, "Missing address for product: " + std::string(ProductName(cfg.product))};
  }
  return ProductForId(cfg.product);
}

ModelBinding ModelBindingForProduct(std::string_view product) {
  const std::optional<ProductId> id = ParseProductId(product);
  if (!id) {
    throw std::system_error{config::errc::invalid_config, "Unknown product: " + std::string(product) + "; name one of " +
                           ProductNames()};
  }
  ModelBinding cfg;
  cfg.product = *id;
  cfg.protocol = DefaultRoute(*id).protocol;
  cfg.address = DefaultAddressFor(*id);
  cfg.api_key = ApiKeyFromEnvironment(*id);
  return cfg;
}

}  // namespace pu::products
