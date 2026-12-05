// SPDX-License-Identifier: GPL-3.0-only
#include "pu/model/gateway.hpp"

#include "pu/model/backend.hpp"
#include "pu/core/base.hpp"

#include "pu/llm/model_listing.hpp"
#include "pu/llm/openai_provider.hpp"
#include "pu/llm/protocol_spec.hpp"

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

// The factories and probe bodies a protocol brings are in its own file, so a row here names them
// through the protocol's shape rather than restating them.
const ProtocolSpec& Spec(model::Protocol protocol) {
  return ProtocolSpecs()[static_cast<std::size_t>(protocol)];
}

// The headers a listing read carries beyond the bearer token. Every protocol answers none here
// except Anthropic's, which states a version on every route.
std::vector<std::string> NoListingHeaders() { return {}; }

// A route that takes everything the protocol offers, which is every row but the two Tencent ones.
// Spelled as one call so a field added to `RouteSpec` reaches them all rather than the nine
// rows this file writes out.
model::RouteSpec ListedRoute(model::Protocol protocol, std::string_view default_host) {
  const ProtocolSpec& shape = Spec(protocol);
  return model::RouteSpec{
      .protocol = protocol,
      .default_host = default_host,
      .endpoint_path = shape.endpoint_path,
      .make_probe_body = shape.probe_body,
      .make_provider = shape.make_provider,
      .make_listing = shape.make_listing,
      .listing_headers = shape.listing_headers,
      .transcription_path = {},
      .attachments = shape.attachments,
  };
}

// claims to be, which build of it, which domain it came from. Fixed because they describe the
// caller, not the request -- a proxy that asks for `X-Requested-With` asks it every time.
constexpr std::array<std::string_view, 9> kTencentRequestHeaders = {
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
std::vector<std::string> TencentTurnHeaders(std::string_view conversation_id) {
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
std::vector<std::string> TencentListingHeaders() {
  std::vector<std::string> headers;
  for (const std::string_view line : kTencentRequestHeaders) headers.emplace_back(line);
  const std::vector<std::string> turn = TencentTurnHeaders(uuid::Generate());
  headers.insert(headers.end(), turn.begin(), turn.end());
  return headers;
}

std::unique_ptr<pu::ModelLister> MakeTencentListing() {
  return std::make_unique<TencentModelLister>(TencentListingHeaders());
}

}  // namespace

// One array per product. A protocol owns its host and path, so two products on one protocol need an
// array each: they dial different addresses.
const std::array<model::RouteSpec, 1> kOllamaRoutes = {{
    ListedRoute(model::Protocol::kOllamaNative, "http://localhost:11434"),
}};

// The cloud service answers both this and the native route; this build claims the one whose
// catalogue the lister reads.
const std::array<model::RouteSpec, 1> kOllamaCloudRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://ollama.com/v1"),
}};

const std::array<model::RouteSpec, 2> kOpenAIRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_host = "https://api.openai.com/v1",
        .endpoint_path = Spec(model::Protocol::kChatCompletions).endpoint_path,
        .make_probe_body = Spec(model::Protocol::kChatCompletions).probe_body,
        .make_provider = Spec(model::Protocol::kChatCompletions).make_provider,
        .make_listing = Spec(model::Protocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentFormat::kChatCompletionsBlocks,
    },
    // The same product's other route: turns are item lists, the system prompt is `instructions`
    // and the reply is a stream of typed events. A picture is an `input_image` item; a file has
    // no block here.
    {
        .protocol = model::Protocol::kResponses,
        .default_host = "https://api.openai.com/v1",
        .endpoint_path = "/responses",
        .make_probe_body = Spec(model::Protocol::kResponses).probe_body,
        .make_provider = Spec(model::Protocol::kResponses).make_provider,
        .make_listing = Spec(model::Protocol::kResponses).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentFormat::kChatCompletionsBlocks,
    },
}};

const std::array<model::RouteSpec, 1> kDeepSeekRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://api.deepseek.com/v1"),
}};

// The product answers the Responses wire per model: a Nemotron id is routed to a responses
// backend, while a model the product does not route there answers 404 "page not found". The
// route is declared so the page can offer it; the catalogue and the turn say what each model
// supports.
const std::array<model::RouteSpec, 2> kNimRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1"),
    ListedRoute(model::Protocol::kResponses, "https://integrate.api.nvidia.com/v1"),
}};

// The product whose routes differ in more than the path: `chat` sends the key as a bearer and
// carries Tencent's CLI headers, `messages` reads it from `x-api-key`, wants a version header,
// needs none of those, and takes a turn with no `max_tokens`. Only `messages` carries a document
// block. `responses` sits at the product root and reuses the chat route's styling.
const std::array<model::RouteSpec, 3> kTencentRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_host = "https://copilot.tencent.com/v2",
        .endpoint_path = "/chat/completions",
        .make_probe_body = Spec(model::Protocol::kChatCompletions).probe_body,
        // The protocol's own factory, not a wrapper around it: the only thing this product adds is
        // the header set below, so the row states it rather than restating the provider.
        .make_provider = Spec(model::Protocol::kChatCompletions).make_provider,
        .make_listing = &MakeTencentListing,
        .listing_headers = &TencentListingHeaders,
        .transcription_path = {},
        .attachments = Spec(model::Protocol::kChatCompletions).attachments,
        .static_headers = kTencentRequestHeaders,
        .per_turn_headers = &TencentTurnHeaders,
        .billing = {model::BillingKind::kReported, "credit", "credits"},
    },
    {
        .protocol = model::Protocol::kMessages,
        .default_host = "https://copilot.tencent.com/v1",
        .endpoint_path = Spec(model::Protocol::kMessages).endpoint_path,
        .make_probe_body = Spec(model::Protocol::kMessages).probe_body,
        .make_provider = Spec(model::Protocol::kMessages).make_provider,
        // `/v3/config` is the product's catalogue and both routes read it with this lister.
        .make_listing = &MakeTencentListing,
        .listing_headers = &TencentListingHeaders,
        .transcription_path = {},
        .attachments = Spec(model::Protocol::kMessages).attachments,
        // This route is billed the same way, and sends none of the CLI headers above: the protocol
        // reads a key from `x-api-key` and calls itself a browser nowhere in the request.
        .billing = {model::BillingKind::kReported, "credit", "credits"},
    },
    {
        .protocol = model::Protocol::kResponses,
        .default_host = "https://copilot.tencent.com",
        .endpoint_path = Spec(model::Protocol::kResponses).endpoint_path,
        .make_probe_body = Spec(model::Protocol::kResponses).probe_body,
        .make_provider = Spec(model::Protocol::kResponses).make_provider,
        .make_listing = &MakeTencentListing,
        .listing_headers = &TencentListingHeaders,
        .transcription_path = {},
        .attachments = Spec(model::Protocol::kResponses).attachments,
        .static_headers = kTencentRequestHeaders,
        .per_turn_headers = &TencentTurnHeaders,
        .billing = {model::BillingKind::kReported, "credit", "credits"},
    },
}};

// A llama.cpp server speaks the chat-completions protocol. Its key is optional: `--api-key` exists
// and most copies are started without it. It is the one row that transcribes, and only where a
// multimodal projector is loaded.
const std::array<model::RouteSpec, 1> kLlamaRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_host = "http://localhost:8080/v1",
        .endpoint_path = Spec(model::Protocol::kChatCompletions).endpoint_path,
        .make_probe_body = Spec(model::Protocol::kChatCompletions).probe_body,
        .make_provider = Spec(model::Protocol::kChatCompletions).make_provider,
        .make_listing = Spec(model::Protocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = "/audio/transcriptions",
        .attachments = Spec(model::Protocol::kChatCompletions).attachments,
    },
}};

// The Messages protocol carries a block list rather than a string: a picture and a file both arrive.
const std::array<model::RouteSpec, 1> kAnthropicRoutes = {{
    ListedRoute(model::Protocol::kMessages, "https://api.anthropic.com/v1"),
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
        .routes = kOllamaRoutes,
    },
    model::Gateway{
        .id = model::GatewayId::kOllamaCloud,
        .name = "ollama-cloud",
        .api_key_env = "OLLAMA_API_KEY",
        .routes = kOllamaCloudRoutes,
    },
    model::Gateway{
        .id = model::GatewayId::kOpenAI,
        .name = "openai",
        .api_key_env = "OPENAI_API_KEY",
        .routes = kOpenAIRoutes,
    },
    model::Gateway{
        .id = model::GatewayId::kDeepSeek,
        .name = "deepseek",
        .api_key_env = "DEEPSEEK_API_KEY",
        .routes = kDeepSeekRoutes,
    },
    model::Gateway{
        .id = model::GatewayId::kNim,
        .name = "nvidia",
        .api_key_env = "NVIDIA_API_KEY",
        .routes = kNimRoutes,
    },
    // `credit` is what this call cost, not an account balance, in the product's own credits.
    // A catalogue id here is unique inside this proxy rather than across products, so the
    // product's name goes in front. The billing field itself rides on the route, because a
    // product's two protocols may one day be priced differently.
    model::Gateway{
        .id = model::GatewayId::kTencent,
        .name = "tencent",
        .api_key_env = "TENCENT_API_KEY",
        .prefixes_agent_name = true,
        .routes = kTencentRoutes,
    },
    model::Gateway{
        .id = model::GatewayId::kLlamaCpp,
        .name = "llamacpp",
        .api_key_env = "LLAMA_API_KEY",
        .key_required = false,
        .routes = kLlamaRoutes,
    },
    model::Gateway{
        .id = model::GatewayId::kAnthropic,
        .name = "anthropic",
        .api_key_env = "ANTHROPIC_API_KEY",
        .routes = kAnthropicRoutes,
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

const RouteSpec& RouteSpecFor(GatewayId id, std::optional<Protocol> protocol) {
  const std::span<const RouteSpec> protocols = GatewayForId(id).routes;
  if (protocol.has_value()) {
    for (const RouteSpec& route : protocols) {
      if (route.protocol == *protocol) return route;
    }
  }
  return protocols.front();
}

const RouteSpec& EffectiveRoute(GatewayId id, Protocol protocol) {
  const RouteSpec& listed = RouteSpecFor(id, protocol);
  // A listed route is the product's own answer and outranks anything derived here.
  if (listed.protocol == protocol) return listed;

  // Otherwise the product does not carry this protocol in its row, and the route is the bare
  // protocol: the protocol's own factories, the protocol's own path, and none of the product's
  // styling. It is built once per protocol in a static so the reference stays valid.
  static std::array<std::optional<RouteSpec>, static_cast<std::size_t>(kProtocolCount)>
      derived;
  std::optional<RouteSpec>& slot = derived[static_cast<std::size_t>(protocol)];
  if (!slot.has_value()) {
    const Gateway& gateway = GatewayForId(id);
    const RouteSpec& first = gateway.routes.front();
    const llm::ProtocolSpec& shape = llm::ProtocolSpecs()[static_cast<std::size_t>(protocol)];
    slot = RouteSpec{
        .protocol = protocol,
        .default_host = first.default_host,
        .endpoint_path = shape.endpoint_path,
        .make_probe_body = shape.probe_body,
        .make_provider = shape.make_provider,
        .make_listing = first.make_listing,
        .listing_headers = first.listing_headers,
        .transcription_path = {},
        .attachments = shape.attachments,
        .static_headers = first.static_headers,
        .per_turn_headers = first.per_turn_headers,
        .billing = first.billing,
    };
  }
  return *slot;
}


bool CarriesProtocol(GatewayId id, Protocol protocol) {
  for (const RouteSpec& route : GatewayForId(id).routes) {
    if (route.protocol == protocol) return true;
  }
  return false;
}

AttachmentFormat RouteAttachments(GatewayId id, Protocol protocol) {
  return EffectiveRoute(id, protocol).attachments;
}

std::string GatewaysTakingFiles() {
  // Each product with a route that carries the block-list shape, named once however many routes
  // it has.
  std::string names;
  for (const Gateway& gateway : Gateways()) {
    bool takes_files = false;
    for (const RouteSpec& protocol : gateway.routes) {
      if (protocol.attachments == AttachmentFormat::kMessagesBlocks) takes_files = true;
    }
    if (!takes_files) continue;
    if (!names.empty()) names += " or ";
    names += gateway.name;
  }
  return names;
}

}  // namespace pu::model
