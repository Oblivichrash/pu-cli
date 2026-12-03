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

struct Backend;

// A product is what a reader has an account with: one address, one key, one catalogue. It is
// not a wire, because one product may answer several.
enum class GatewayId {
  kOllama,
  kOllamaCloud,
  kOpenAI,
  kDeepSeek,
  kNim,
  kTencent,
  kAnthropic,
  kLlamaCpp,
};

// The wire a turn travels on, named after the protocol rather than a product. `kOllamaNative`
// says by its name that it is one server's own API and not one others adopt. `kCount` is last.
enum class WireProtocol {
  kChatCompletions,
  kOllamaNative,
  kMessages,
  kResponses,
  kCount,
};

inline constexpr int kWireProtocolCount = static_cast<int>(WireProtocol::kCount);

enum class BillingKind {
  kNone,
  kReported,
};

struct Billing {
  BillingKind kind = BillingKind::kNone;
  std::string_view field;
  std::string_view unit;
};

// How a wire carries a picture or a document.
enum class AttachmentWire {
  kNone,
  kChatCompletionsBlocks,
  kMessagesBlocks,
  kOllamaNativeImages,
};

// The names a file, a command line and an API answer use. The enum value is the index into
// `ProtocolNames()`.
std::span<const std::string_view> ProtocolNames();
std::string_view ProtocolName(WireProtocol protocol);
std::optional<WireProtocol> ParseProtocol(std::string_view name);

// The names, as one comma-separated list, for a refusal that has to say what it would accept.
std::string_view ProtocolNamesList();

// One route a product answers. Everything that differs between the routes of one product lives
// here, so the router never branches on which product it is looking at.
struct WireVariant {
  WireProtocol protocol;
  std::string_view default_host;
  std::string_view endpoint_path;
  std::string (*make_probe_body)(const Backend&, std::string_view prompt);
  std::unique_ptr<pu::LLMProvider> (*make_provider)(const Backend&,
                                                    std::shared_ptr<pu::http::HttpClient>);
  std::unique_ptr<pu::ModelLister> (*make_listing)();
  std::vector<std::string> (*listing_headers)();
  std::string_view transcription_path;
  AttachmentWire attachments = AttachmentWire::kNone;
};

std::string DefaultHostFor(GatewayId id, std::optional<WireProtocol> protocol = std::nullopt);

std::string_view GatewayEndpointPath(GatewayId id);

std::string_view GatewayTranscriptionPath(GatewayId id);

const char* GatewayName(GatewayId id);
std::string GatewayNames();

std::optional<GatewayId> ParseGatewayId(std::string_view name);

std::string_view ApiKeyEnvFor(GatewayId id);

std::optional<std::string> ApiKeyFromEnvironment(GatewayId id);

bool GatewayKeyRequired(GatewayId id);

bool GatewayPrefixesAgentName(GatewayId id);

Billing GatewayBilling(GatewayId id);

struct Gateway {
  GatewayId id;
  std::string_view name;
  std::string_view api_key_env;
  bool key_required = true;
  Billing billing{};
  bool prefixes_agent_name = false;
  // Never empty: a product whose one route has no peculiarity still lists it.
  std::span<const WireVariant> wires;
};

void InstallGatewayTable();

std::span<const Gateway> Gateways();

const Gateway* FindGateway(std::string_view name);

const Gateway& GatewayForId(GatewayId id);

// The route `protocol` names, or the product's first route when it has no such route. Absence of
// a wire means the first route, which is what a file naming only a product gets.
const WireVariant& WireFor(GatewayId id, std::optional<WireProtocol> protocol);

// The route a product defaults to: the first it lists.
inline const WireVariant& DefaultWire(GatewayId id) { return WireFor(id, std::nullopt); }

// Whether the product answers this protocol. A file naming a wire its product does not carry is
// refused at load: falling back would send the turn to a route that carries other things.
bool CarriesWire(GatewayId id, WireProtocol protocol);

AttachmentWire GatewayAttachments(GatewayId id, WireProtocol protocol);

std::string GatewaysTakingFiles();

}  // namespace pu::model
