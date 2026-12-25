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
  cfg.temperature = json::ValueOrDefault<float>(j, "temperature", 0.7f);
  cfg.max_tokens = json::OptionalOrDefault<int>(j, "max_tokens");
  cfg.top_p = json::OptionalOrDefault<float>(j, "top_p");
  cfg.frequency_penalty = json::OptionalOrDefault<float>(j, "frequency_penalty");
  cfg.presence_penalty = json::OptionalOrDefault<float>(j, "presence_penalty");
  cfg.seed = json::OptionalOrDefault<int>(j, "seed");
  cfg.top_k = json::OptionalOrDefault<int>(j, "top_k");
  cfg.stop = json::StringArrayOrEmpty(j, "stop");
  if (json::HasKey(j, "response_schema")) cfg.response_schema = j.at("response_schema");
  cfg.context_window = json::OptionalOrDefault<int>(j, "context_window");
  cfg.transcription_address = json::OptionalOrDefault<std::string>(j, "transcription_address");
  cfg.transcription_path = json::ValueOrDefault<std::string>(j, "transcription_path", "");
  cfg.transcription_model = json::OptionalOrDefault<std::string>(j, "transcription_model");
  cfg.transcription_api_key = json::OptionalOrDefault<std::string>(j, "transcription_api_key");
  cfg.speech_address = json::OptionalOrDefault<std::string>(j, "speech_address");
  cfg.speech_voice = json::OptionalOrDefault<std::string>(j, "speech_voice");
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
        key == "reasoning_budget" || key.rfind("transcription_", 0) == 0 ||
        key.rfind("speech_", 0) == 0) {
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
  cfg.address = DefaultAddressFor(*id, cfg.protocol);
  cfg.api_key = ApiKeyFromEnvironment(*id);
  return cfg;
}

}  // namespace pu::products
