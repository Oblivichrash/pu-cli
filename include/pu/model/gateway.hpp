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
  // What the product's own client says about itself on every request, fixed because it
  // describes the caller rather than the turn: a proxy that asks for a browser's
  // `X-Requested-With` asks the same question every time. Empty for every row but one.
  std::span<const std::string_view> static_headers{};
  // The headers a product derives from the turn itself -- an id that makes a retry idempotent,
  // a session the far side groups turns by -- which is why they are a call rather than a list.
  // Given the conversation's id, which the router mints once per run. Null where the protocol's
  // own headers are the whole answer, which is every row but one.
  std::vector<std::string> (*per_turn_headers)(std::string_view conversation_id) = nullptr;
  // What this call costs, read in the protocol layer through `ResponseShape`. Absent where the
  // product reports no price, which is what `BillingKind::kNone` says.
  Billing billing{};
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

// What this call costs on the route in force. A product's two routes may be billed differently,
// and one of them may report nothing, so this is a route's fact rather than a product's.
Billing GatewayBilling(GatewayId id, std::optional<WireProtocol> protocol = std::nullopt);

struct Gateway {
  GatewayId id;
  std::string_view name;
  std::string_view api_key_env;
  bool key_required = true;
  bool prefixes_agent_name = false;
  // A product's billing when every route shares it. A route that states its own overrides this,
  // so the two halves of a product that prices its wires differently say so where they differ.
  Billing billing{};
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

// The route `protocol` names, synthesised when the product's row does not list it: a reader may
// be talking to a proxy that answers a protocol its vendor's row never mentions, and a route
// the table does not carry is still a route the build knows how to speak. The synthesised route
// is the bare protocol -- its own factories and path -- carrying none of the product's styling.
const WireVariant& RouteOn(GatewayId id, WireProtocol protocol);

// Whether asking `id` for `protocol` would send a request that cannot succeed: the product's
// requests carry its own client headers, and the wire asked for is not one its row lists, so
// nothing would supply them. Every other combination is allowed.
bool NeedsProductStyling(GatewayId id, WireProtocol protocol);

// The route a product defaults to: the first it lists.
inline const WireVariant& DefaultWire(GatewayId id) { return WireFor(id, std::nullopt); }

// Whether the product answers this protocol. A file naming a wire its product does not carry is
// refused at load: falling back would send the turn to a route that carries other things.
bool CarriesWire(GatewayId id, WireProtocol protocol);

AttachmentWire GatewayAttachments(GatewayId id, WireProtocol protocol);

std::string GatewaysTakingFiles();

}  // namespace pu::model
