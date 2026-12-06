// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pu/model/listing.hpp"

namespace pu {

class LLMProvider;
class ModelLister;

namespace http {
class HttpClient;
}

}  // namespace pu

namespace pu::model {

struct Endpoint;

enum class VendorId {
  kOllama,
  kOllamaCloud,
  kOpenAI,
  kDeepSeek,
  kNim,
  kTencent,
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

struct RouteSpec {
  Protocol protocol;
  std::string_view default_address;
  std::string_view endpoint_path;
  std::string (*make_probe_body)(const Endpoint&, std::string_view prompt);
  std::unique_ptr<pu::LLMProvider> (*make_provider)(const Endpoint&,
                                                    std::shared_ptr<pu::http::HttpClient>);
  std::unique_ptr<pu::ModelLister> (*make_listing)();
  std::vector<std::string> (*listing_headers)();
  std::string_view transcription_path;
  AttachmentFormat attachments = AttachmentFormat::kNone;
  std::span<const std::string_view> static_headers{};
  std::vector<std::string> (*per_turn_headers)(std::string_view conversation_id) = nullptr;
  Billing billing{};
  // The keys this route reads from agents.json's endpoint object. A key a route
  // does not name is refused rather than ignored, so a value cannot sit in the
  // file meaning nothing. The vocabulary of a level is not here: which words a
  // model answers is the model's own answer, read from its catalogue.
  std::span<const std::string_view> keys{};
};

// The levels a model says its own chat template renders, highest-alias only.
// The vocabulary is the vendor's, so it is read from the catalogue rather than
// kept as a second list here that would drift from it.
std::vector<std::string> RouteEffortNames(VendorId id, Protocol protocol);

std::string DefaultAddressFor(VendorId id, std::optional<Protocol> protocol = std::nullopt);

std::string_view VendorTranscriptionPath(VendorId id);

const char* VendorName(VendorId id);
std::string VendorNames();

std::optional<VendorId> ParseVendorId(std::string_view name);

std::string_view ApiKeyEnvFor(VendorId id);

std::optional<std::string> ApiKeyFromEnvironment(VendorId id);

bool VendorKeyRequired(VendorId id);

bool VendorPrefixesAgentName(VendorId id);

Billing VendorBilling(VendorId id, std::optional<Protocol> protocol = std::nullopt);

struct Vendor {
  VendorId id;
  std::string_view name;
  std::string_view api_key_env;
  bool key_required = true;
  bool prefixes_agent_name = false;
  Billing billing{};
  std::span<const RouteSpec> routes;
};

void InstallVendorTable();

std::span<const Vendor> Vendors();

const Vendor* FindVendor(std::string_view name);

const Vendor& VendorForId(VendorId id);

const RouteSpec& RouteSpecFor(VendorId id, std::optional<Protocol> protocol);

// A route the vendor's row does not list, assembled from the protocol's own
// shape. There is one assembled copy per vendor and protocol, so two vendors
// asking for the same protocol do not share a row.
const RouteSpec& EffectiveRoute(VendorId id, Protocol protocol);

inline const RouteSpec& DefaultRoute(VendorId id) { return RouteSpecFor(id, std::nullopt); }

bool CarriesProtocol(VendorId id, Protocol protocol);

AttachmentFormat RouteAttachments(VendorId id, Protocol protocol);

std::string VendorsTakingFiles();

}  // namespace pu::model
