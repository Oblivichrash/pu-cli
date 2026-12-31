// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pu/products/model_listing.hpp"
#include "pu/products/reasoning.hpp"

namespace pu {

class LLMProvider;

namespace http {
class HttpClient;
}

namespace products {
class RouteAdapter;
}

}  // namespace pu

namespace pu::core {
struct AuthSpec;
}

namespace pu::products {

struct ModelBinding;

enum class ProductId {
  kOllama,
  kOpenAI,
  kDeepSeek,
  kNim,
  kWorkBuddy,
  kAnthropic,
  kLlamaCpp,
};

enum class Protocol {
  kChatCompletions,
  kOllamaNative,
  kMessages,
  kResponses,
  kCount,
};

inline constexpr int kProtocolCount = static_cast<int>(Protocol::kCount);

enum class BillingKind {
  kNone,
  kReported,
};

enum class KeyRequirement {
  kRequired,
  kOptional,
};

struct Billing {
  BillingKind kind = BillingKind::kNone;
  std::string_view field;
  std::string_view unit;
};

struct UsageFieldPath {
  std::string_view parent{};
  std::string_view field{};
};

struct UsageShape {
  std::string_view usage_field = "usage";
  std::string_view prompt_tokens_field = "prompt_tokens";
  std::string_view completion_tokens_field = "completion_tokens";
  std::string_view total_tokens_field = "total_tokens";
  std::string_view reasoning_tokens_parent = "completion_tokens_details";
  std::string_view reasoning_tokens_field = "reasoning_tokens";
  std::vector<UsageFieldPath> cached_token_fields{
      {"prompt_tokens_details", "cached_tokens"},
      {"", "prompt_cache_hit_tokens"},
      {"", "cached_tokens"},
  };
};

std::span<const std::string_view> ProtocolNames();
std::string_view ProtocolName(Protocol protocol);
std::optional<Protocol> ParseProtocol(std::string_view name);

std::string_view ProtocolNamesList();

using RouteAdapterFactory = std::shared_ptr<RouteAdapter> (*)();

struct RouteSpec {
  Protocol protocol;
  std::string_view default_address;
  RouteAdapterFactory make_adapter = nullptr;
  std::string_view transcription_path;
  KeyRequirement key_requirement = KeyRequirement::kRequired;
  ReasoningControl reasoning_control = ReasoningControl::kNone;
  ReasoningEchoSpec reasoning_echo{};
  UsageShape usage_shape{};
  std::optional<bool> server_state;
  std::optional<core::AuthSpec> auth;
};

std::string DefaultAddressFor(ProductId id, std::optional<Protocol> protocol = std::nullopt);

std::string_view ProductTranscriptionPath(ProductId id);

const char* ProductName(ProductId id);
std::string ProductNames();

std::optional<ProductId> ParseProductId(std::string_view name);

std::string_view ApiKeyEnvFor(ProductId id);

std::optional<std::string> ApiKeyFromEnvironment(ProductId id);

bool RouteKeyRequired(ProductId id, Protocol protocol);

bool ProductPrefixesAgentName(ProductId id);

Billing ProductBilling(ProductId id, std::optional<Protocol> protocol = std::nullopt);

struct Product {
  ProductId id;
  std::string_view name;
  std::string_view api_key_env;
  bool prefixes_agent_name = false;
  Billing billing{};
  std::span<const RouteSpec> routes;
};

std::span<const Product> Products();

const Product* FindProduct(std::string_view name);

const Product& ProductForId(ProductId id);

const RouteSpec& RouteSpecFor(ProductId id, std::optional<Protocol> protocol);

inline const RouteSpec& DefaultRoute(ProductId id) { return RouteSpecFor(id, std::nullopt); }

bool CarriesProtocol(ProductId id, Protocol protocol);
std::shared_ptr<RouteAdapter> RouteAdapterFor(ProductId id, Protocol protocol);

}  // namespace pu::products
