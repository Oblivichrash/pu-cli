// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pu/products/listing.hpp"
#include "pu/products/reasoning.hpp"
#include "pu/products/usage_shape.hpp"

namespace pu {

class LLMProvider;

namespace http {
class HttpClient;
}

namespace llm {
class RouteAdapter;
}

}  // namespace pu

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

std::span<const std::string_view> ProtocolNames();
std::string_view ProtocolName(Protocol protocol);
std::optional<Protocol> ParseProtocol(std::string_view name);

std::string_view ProtocolNamesList();

using RouteAdapterFactory = std::shared_ptr<llm::RouteAdapter> (*)();

struct RouteSpec {
  Protocol protocol;
  std::string_view default_address;
  RouteAdapterFactory make_adapter = nullptr;
  std::string_view transcription_path;
  Billing billing{};
  KeyRequirement key_requirement = KeyRequirement::kRequired;
  ReasoningControl reasoning_control = ReasoningControl::kNone;
  UsageShape usage_shape{};
  std::optional<bool> server_state;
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
std::shared_ptr<llm::RouteAdapter> RouteAdapterFor(ProductId id, Protocol protocol);

}  // namespace pu::products
