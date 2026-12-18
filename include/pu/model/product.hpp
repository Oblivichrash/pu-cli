// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/llm/error.hpp"
#include "pu/model/listing.hpp"
#include "pu/model/usage_shape.hpp"

namespace pu {

class LLMProvider;

namespace http {
class HttpClient;
}

namespace llm {
class ModelLister;
}

}  // namespace pu

namespace pu::model {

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

enum class AttachmentFormat {
  kNone,
  kChatCompletionsBlocks,
  kMessagesBlocks,
  kOllamaNativeImages,
};

std::span<const std::string_view> ProtocolNames();
std::string_view ProtocolName(Protocol protocol);
std::optional<Protocol> ParseProtocol(std::string_view name);

std::string_view ProtocolNamesList();

using RequestNormalizer = void (*)(boost::json::value&);

struct RouteSpec {
  Protocol protocol;
  std::string_view default_address;
  // The catalogue is the product's, so a route may answer with another one.
  std::unique_ptr<llm::ModelLister> (*make_listing)();
  std::vector<std::string> (*listing_headers)();
  std::string_view transcription_path;
  AttachmentFormat attachments = AttachmentFormat::kNone;
  std::span<const std::string_view> static_headers{};
  std::vector<std::string> (*per_turn_headers)(std::string_view conversation_id) = nullptr;
  Billing billing{};
  KeyRequirement key_requirement = KeyRequirement::kRequired;
  // The keys this route reads from agents.json's endpoint object. A key a route
  // does not name is refused rather than ignored, so a value cannot sit in the
  // file meaning nothing.
  std::span<const std::string_view> keys{};
  UsageShape usage_shape{};
  RequestNormalizer normalize_request = nullptr;
  // Answers what became of a request the upstream named by one of its own business
  // codes; a default-constructed errc when the code means nothing on this route.
  llm::errc (*business_kind)(std::string_view code) = nullptr;
  // Words a route reads where its catalogue publishes none. This is the route's
  // measured vocabulary, not a model capability: a catalogue entry that names
  // levels still decides first.
  std::vector<std::string> (*effort_names)() = nullptr;
  // The effort words the catalogue says the selected model accepts.
  std::vector<std::string> (*supported_efforts)(
      const ModelBinding&, const std::shared_ptr<http::HttpClient>&) = nullptr;
  // A route's request rewrite for reasoning fields it owns.
  void (*normalize_reasoning)(boost::json::value&, std::span<const std::string>) = nullptr;
};

// The levels a model says its own chat template renders, highest-alias only.
// The vocabulary is the product's, so it is read from the catalogue rather than
// kept as a second list here that would drift from it.
std::vector<std::string> RouteEffortNames(ProductId id, Protocol protocol);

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

// A route the product's row does not list, assembled from the protocol's own
// shape. There is one assembled copy per product and protocol, so two products
// asking for the same protocol do not share a row.
const RouteSpec& EffectiveRoute(ProductId id, Protocol protocol);

inline const RouteSpec& DefaultRoute(ProductId id) { return RouteSpecFor(id, std::nullopt); }

bool CarriesProtocol(ProductId id, Protocol protocol);

AttachmentFormat RouteAttachments(ProductId id, Protocol protocol);

std::string ProductsTakingFiles();

}  // namespace pu::model
