// SPDX-License-Identifier: GPL-3.0-only
#include "pu/model/gateway.hpp"

#include "pu/model/backend.hpp"
#include "pu/core/base.hpp"

#include "pu/llm/model_listing.hpp"
#include "pu/llm/openai_provider.hpp"
#include "pu/llm/wire_shape.hpp"

#include <array>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The table that says which provider a gateway makes. A provider and a lister are `llm`'s
// types, so the row that names them is written here rather than beside the ways to look a
// gateway up: the data about a product stays in `model`, the factories that open it do not.
// Looking a gateway up still works from below `llm`, because the table is installed into
// `model` through `InstallGatewayTable` rather than reached for from underneath.
namespace pu::llm {

namespace {

// The factories and probe bodies a wire brings are in its own file, so a row here names them
// through the wire's shape rather than restating them.
const WireShape& Wire(model::WireProtocol protocol) {
  return Wires()[static_cast<std::size_t>(protocol)];
}

// The headers a listing read carries beyond the bearer token. Every wire answers none here
// except Anthropic's, which states a version on every route.
std::vector<std::string> NoListingHeaders() { return {}; }

// A route that takes everything the wire offers, which is every row but the two CodeBuddy ones.
// Spelled as one call so a field added to `WireVariant` reaches them all rather than the nine
// rows this file writes out.
model::WireVariant ListedRoute(model::WireProtocol protocol, std::string_view default_host,
                           std::string_view endpoint_path, model::AttachmentWire attachments) {
  const WireShape& shape = Wire(protocol);
  return model::WireVariant{
      .protocol = protocol,
      .default_host = default_host,
      .endpoint_path = endpoint_path,
      .make_probe_body = shape.probe_body,
      .make_provider = shape.make_provider,
      .make_listing = shape.make_listing,
      .listing_headers = shape.listing_headers,
      .transcription_path = {},
      .attachments = attachments,
  };
}

// claims to be, which build of it, which domain it came from. Fixed because they describe the
// caller, not the request -- a proxy that asks for `X-Requested-With` asks it every time.
constexpr std::array<std::string_view, 9> kCodeBuddyStaticHeaders = {
    "X-Requested-With: XMLHttpRequest",
    "X-Domain: www.codebuddy.ai",
    "X-Product: SaaS",
    "X-Agent-Intent: craft",
    "X-IDE-Type: CLI",
    "X-IDE-Name: CLI",
    "X-IDE-Version: 1.0.7",
    "User-Agent: CLI/1.0.7 CodeBuddy/1.0.7",
    "x-stainless-lang: js",
};

// The rest of them change per request: an id the far side groups a conversation's turns by, and
// three that make a retried request recognisable as the same one rather than a second turn.
std::vector<std::string> CodeBuddyTurnHeaders(std::string_view conversation_id) {
  const auto hex_id = [] {
    std::string hex;
    hex.reserve(32);
    for (const char c : uuid::Generate()) {
      if (c != '-') hex += c;
    }
    return hex;
  };
  return {
      "X-Conversation-ID: " + std::string(conversation_id),
      "X-Conversation-Request-ID: " + hex_id(),
      "X-Conversation-Message-ID: " + hex_id(),
      "X-Request-ID: " + hex_id(),
      "X-User-Id: " + uuid::Generate(),
      "x-stainless-package-version: 5.10.1",
      "x-stainless-runtime: node",
  };
}

// The header list a listing read sends: the same set, with a conversation id of its own because
// a catalogue read is not part of any turn.
std::vector<std::string> CodeBuddyListingHeaders() {
  std::vector<std::string> headers;
  for (const std::string_view line : kCodeBuddyStaticHeaders) headers.emplace_back(line);
  const std::vector<std::string> turn = CodeBuddyTurnHeaders(uuid::Generate());
  headers.insert(headers.end(), turn.begin(), turn.end());
  return headers;
}

std::unique_ptr<pu::ModelLister> MakeCodeBuddyListing() {
  return std::make_unique<CodeBuddyModelLister>(CodeBuddyListingHeaders());
}

}  // namespace

// One array per product. A wire owns its host and path, so two products on one protocol need an
// array each: they dial different addresses.
const std::array<model::WireVariant, 1> kOllamaWires = {{
    ListedRoute(model::WireProtocol::kOllamaNative, "http://localhost:11434", "/api/chat",
            model::AttachmentWire::kOllamaNativeImages),
}};

// The cloud service answers both this and the native route; this build claims the one whose
// catalogue the lister reads.
const std::array<model::WireVariant, 1> kOllamaCloudWires = {{
    ListedRoute(model::WireProtocol::kChatCompletions, "https://ollama.com/v1", "/chat/completions",
            model::AttachmentWire::kChatCompletionsBlocks),
}};

const std::array<model::WireVariant, 2> kOpenAIWires = {{
    {
        .protocol = model::WireProtocol::kChatCompletions,
        .default_host = "https://api.openai.com/v1",
        .endpoint_path = "/chat/completions",
        .make_probe_body = Wire(model::WireProtocol::kChatCompletions).probe_body,
        .make_provider = Wire(model::WireProtocol::kChatCompletions).make_provider,
        .make_listing = Wire(model::WireProtocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kChatCompletionsBlocks,
    },
    // The same product's other route: turns are item lists, the system prompt is `instructions`
    // and the reply is a stream of typed events. A picture is an `input_image` item; a file has
    // no block here.
    {
        .protocol = model::WireProtocol::kResponses,
        .default_host = "https://api.openai.com/v1",
        .endpoint_path = "/responses",
        .make_probe_body = Wire(model::WireProtocol::kResponses).probe_body,
        .make_provider = Wire(model::WireProtocol::kResponses).make_provider,
        .make_listing = Wire(model::WireProtocol::kResponses).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kChatCompletionsBlocks,
    },
}};

const std::array<model::WireVariant, 1> kDeepSeekWires = {{
    ListedRoute(model::WireProtocol::kChatCompletions, "https://api.deepseek.com/v1",
            "/chat/completions", model::AttachmentWire::kChatCompletionsBlocks),
}};

const std::array<model::WireVariant, 1> kNimWires = {{
    ListedRoute(model::WireProtocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
            "/chat/completions", model::AttachmentWire::kChatCompletionsBlocks),
}};

// The product whose two routes differ in more than the path: `chat` sends the key as a bearer
// and carries CodeBuddy's CLI headers, `messages` reads it from `x-api-key`, wants a version
// header, needs none of those, and takes a turn with no `max_tokens`. Only `messages` carries a
// document block, which is the only way a file reaches this product.
const std::array<model::WireVariant, 2> kTencentWires = {{
    {
        .protocol = model::WireProtocol::kChatCompletions,
        .default_host = "https://copilot.tencent.com/v2",
        .endpoint_path = "/chat/completions",
        .make_probe_body = Wire(model::WireProtocol::kChatCompletions).probe_body,
        // The wire's own factory, not a wrapper around it: the only thing this product adds is
        // the header set below, so the row states it rather than restating the provider.
        .make_provider = Wire(model::WireProtocol::kChatCompletions).make_provider,
        .make_listing = &MakeCodeBuddyListing,
        .listing_headers = &CodeBuddyListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kChatCompletionsBlocks,
        .static_headers = kCodeBuddyStaticHeaders,
        .per_turn_headers = &CodeBuddyTurnHeaders,
        .billing = {model::BillingKind::kReported, "credit", "credits"},
    },
    {
        .protocol = model::WireProtocol::kMessages,
        .default_host = "https://copilot.tencent.com/v1",
        .endpoint_path = "/messages",
        .make_probe_body = Wire(model::WireProtocol::kMessages).probe_body,
        .make_provider = Wire(model::WireProtocol::kMessages).make_provider,
        // `/v3/config` is the product's catalogue and both routes read it with this lister.
        .make_listing = &MakeCodeBuddyListing,
        .listing_headers = &CodeBuddyListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kMessagesBlocks,
        // This route is billed the same way, and sends none of the CLI headers above: the wire
        // reads a key from `x-api-key` and calls itself a browser nowhere in the request.
        .billing = {model::BillingKind::kReported, "credit", "credits"},
    },
}};

// A llama.cpp server speaks the chat-completions wire. Its key is optional: `--api-key` exists
// and most copies are started without it. It is the one row that transcribes, and only where a
// multimodal projector is loaded.
const std::array<model::WireVariant, 1> kLlamaWires = {{
    {
        .protocol = model::WireProtocol::kChatCompletions,
        .default_host = "http://localhost:8080/v1",
        .endpoint_path = "/chat/completions",
        .make_probe_body = Wire(model::WireProtocol::kChatCompletions).probe_body,
        .make_provider = Wire(model::WireProtocol::kChatCompletions).make_provider,
        .make_listing = Wire(model::WireProtocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = "/audio/transcriptions",
        .attachments = model::AttachmentWire::kChatCompletionsBlocks,
    },
}};

// The Messages wire carries a block list rather than a string: a picture and a file both arrive.
const std::array<model::WireVariant, 1> kAnthropicWires = {{
    ListedRoute(model::WireProtocol::kMessages, "https://api.anthropic.com/v1", "/messages",
            model::AttachmentWire::kMessagesBlocks),
}};

// One row per product. A product that answers several routes lists them, so adding a route does
// not lengthen this table or add a name a reader has to know.
const std::array<model::Gateway, 8> kGateways = {
    model::Gateway{
        .id = model::GatewayId::kOllama,
        .name = "ollama",
        // Every row names a variable, so `OLLAMA_API_KEY` reaches a daemon behind a proxy that
        // authenticates; `key_required` is what says the daemon itself usually does not ask.
        .api_key_env = "OLLAMA_API_KEY",
        .key_required = false,
        .wires = kOllamaWires,
    },
    model::Gateway{
        .id = model::GatewayId::kOllamaCloud,
        .name = "ollama-cloud",
        .api_key_env = "OLLAMA_API_KEY",
        .wires = kOllamaCloudWires,
    },
    model::Gateway{
        .id = model::GatewayId::kOpenAI,
        .name = "openai",
        .api_key_env = "OPENAI_API_KEY",
        .wires = kOpenAIWires,
    },
    model::Gateway{
        .id = model::GatewayId::kDeepSeek,
        .name = "deepseek",
        .api_key_env = "DEEPSEEK_API_KEY",
        .wires = kDeepSeekWires,
    },
    model::Gateway{
        .id = model::GatewayId::kNim,
        .name = "nvidia",
        .api_key_env = "NVIDIA_API_KEY",
        .wires = kNimWires,
    },
    // `credit` is what this call cost, not an account balance, in the product's own credits.
    // A catalogue id here is unique inside this proxy rather than across products, so the
    // product's name goes in front. The billing field itself rides on the route, because a
    // product's two wires may one day be priced differently.
    model::Gateway{
        .id = model::GatewayId::kTencent,
        .name = "tencent",
        .api_key_env = "TENCENT_API_KEY",
        .prefixes_agent_name = true,
        .wires = kTencentWires,
    },
    model::Gateway{
        .id = model::GatewayId::kLlamaCpp,
        .name = "llamacpp",
        .api_key_env = "LLAMA_API_KEY",
        .key_required = false,
        .wires = kLlamaWires,
    },
    model::Gateway{
        .id = model::GatewayId::kAnthropic,
        .name = "anthropic",
        .api_key_env = "ANTHROPIC_API_KEY",
        .wires = kAnthropicWires,
    },
};

std::span<const model::Gateway> Table() { return kGateways; }

std::span<const model::Gateway> Rows() { return Table(); }

}  // namespace pu::llm

// The lookup half, defined where a caller below `llm` can reach it. The table is a local of this
// file, so nothing here is a static initialisation: `Installed()` is filled at the entry point.
namespace pu::model {

namespace {

const std::span<const Gateway>*& Installed() {
  static const std::span<const Gateway>* table = nullptr;
  return table;
}

std::span<const Gateway> Fallback() { return llm::Rows(); }

}  // namespace

void InstallGatewayTable() {
  static const std::span<const Gateway> table = Fallback();
  Installed() = &table;
}

std::span<const Gateway> Gateways() {
  const std::span<const Gateway>* table = Installed();
  if (table == nullptr) return Fallback();
  return *table;
}

const Gateway* FindGateway(std::string_view name) {
  for (const Gateway& gateway : Gateways()) {
    if (gateway.name == name) return &gateway;
  }
  return nullptr;
}

const Gateway& GatewayForId(GatewayId id) {
  for (const Gateway& gateway : Gateways()) {
    if (gateway.id == id) return gateway;
  }
  throw GenericError("No gateway answers for " + std::to_string(static_cast<int>(id)));
}

const WireVariant& WireFor(GatewayId id, std::optional<WireProtocol> protocol) {
  const std::span<const WireVariant> wires = GatewayForId(id).wires;
  if (protocol.has_value()) {
    for (const WireVariant& wire : wires) {
      if (wire.protocol == *protocol) return wire;
    }
  }
  return wires.front();
}

namespace {

// The path a protocol answers at when no product states one. A product's row exists to say what
// is *unusual* about it; a route the row does not list is the usual case, which is this table.
std::string_view ProtocolPath(WireProtocol protocol) {
  switch (protocol) {
    case WireProtocol::kChatCompletions: return "/chat/completions";
    case WireProtocol::kOllamaNative: return "/api/chat";
    case WireProtocol::kMessages: return "/messages";
    case WireProtocol::kResponses: return "/responses";
    case WireProtocol::kCount: break;
  }
  return {};
}

// How a protocol carries a picture or a file, which its wire states once and every product on
// it shares: a product cannot make `chat` carry documents, because the document block does not
// exist in that wire's shape.
AttachmentWire ProtocolAttachments(WireProtocol protocol) {
  switch (protocol) {
    case WireProtocol::kChatCompletions: return AttachmentWire::kChatCompletionsBlocks;
    case WireProtocol::kOllamaNative: return AttachmentWire::kOllamaNativeImages;
    case WireProtocol::kMessages: return AttachmentWire::kMessagesBlocks;
    case WireProtocol::kResponses: return AttachmentWire::kChatCompletionsBlocks;
    case WireProtocol::kCount: break;
  }
  return AttachmentWire::kNone;
}

}  // namespace

const WireVariant& RouteOn(GatewayId id, WireProtocol protocol) {
  const WireVariant& listed = WireFor(id, protocol);
  // A listed route is the product's own answer and outranks anything derived here.
  if (listed.protocol == protocol) return listed;

  // Otherwise the product does not carry this wire in its row, and the route is the bare
  // protocol: the wire's own factories, the protocol's own path, and none of the product's
  // styling. It is built once per protocol in a static so the reference stays valid.
  static std::array<std::optional<WireVariant>, static_cast<std::size_t>(kWireProtocolCount)>
      derived;
  std::optional<WireVariant>& slot = derived[static_cast<std::size_t>(protocol)];
  if (!slot.has_value()) {
    const Gateway& gateway = GatewayForId(id);
    const llm::WireShape& shape = llm::Wires()[static_cast<std::size_t>(protocol)];
    slot = WireVariant{
        .protocol = protocol,
        .default_host = gateway.wires.front().default_host,
        .endpoint_path = ProtocolPath(protocol),
        .make_probe_body = shape.probe_body,
        .make_provider = shape.make_provider,
        .make_listing = shape.make_listing,
        .listing_headers = shape.listing_headers,
        .transcription_path = {},
        .attachments = ProtocolAttachments(protocol),
    };
  }
  return *slot;
}

bool NeedsProductStyling(GatewayId id, WireProtocol protocol) {
  const std::span<const WireVariant> wires = GatewayForId(id).wires;
  bool styled = false;
  for (const WireVariant& wire : wires) {
    if (wire.protocol == protocol) return false;  // Listed: the row already says how to speak it.
    if (!wire.static_headers.empty() || wire.per_turn_headers != nullptr) styled = true;
  }
  // A product that styles none of its routes styles none of them; asking for a wire it does not
  // list is the bare protocol, which is what it would have got anyway.
  return styled;
}

bool CarriesWire(GatewayId id, WireProtocol protocol) {
  for (const WireVariant& wire : GatewayForId(id).wires) {
    if (wire.protocol == protocol) return true;
  }
  return false;
}

AttachmentWire GatewayAttachments(GatewayId id, WireProtocol protocol) {
  return RouteOn(id, protocol).attachments;
}

std::string GatewaysTakingFiles() {
  // Each product with a route that carries the block-list shape, named once however many routes
  // it has.
  std::string names;
  for (const Gateway& gateway : Gateways()) {
    bool takes_files = false;
    for (const WireVariant& wire : gateway.wires) {
      if (wire.attachments == AttachmentWire::kMessagesBlocks) takes_files = true;
    }
    if (!takes_files) continue;
    if (!names.empty()) names += " or ";
    names += gateway.name;
  }
  return names;
}

}  // namespace pu::model
