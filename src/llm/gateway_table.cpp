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
// through the wire's shape rather than restating them: a table that held them would be the
// fourth place a wire's reply, its probe and its provider were spelled out side by side.
const WireShape& Wire(model::WireProtocol protocol) {
  return Wires()[static_cast<std::size_t>(protocol)];
}

// The headers a listing read carries beyond the bearer token. Every wire answers none here
// except Anthropic's, which states a version on every route; a product that adds a set of its
// own overrides this per row.
std::vector<std::string> NoListingHeaders() { return {}; }

std::string CodeBuddyConversationId() { return uuid::Generate(); }

std::vector<std::string> CodeBuddyHeaders(const std::string& conversation_id) {
  constexpr const char* kClientVersion = "1.0.7";
  const std::string version = kClientVersion;
  const auto hex_id = [] {
    std::string hex;
    hex.reserve(32);
    for (const char c : uuid::Generate()) {
      if (c != '-') hex += c;
    }
    return hex;
  };
  return {
      "X-Requested-With: XMLHttpRequest",
      "X-Domain: www.codebuddy.ai",
      "X-Product: SaaS",
      "X-Agent-Intent: craft",
      "X-IDE-Type: CLI",
      "X-IDE-Name: CLI",
      "X-IDE-Version: " + version,
      "User-Agent: CLI/" + version + " CodeBuddy/" + version,
      "X-Conversation-ID: " + conversation_id,
      "X-Conversation-Request-ID: " + hex_id(),
      "X-Conversation-Message-ID: " + hex_id(),
      "X-Request-ID: " + hex_id(),
      "X-User-Id: " + uuid::Generate(),
      "x-stainless-lang: js",
      "x-stainless-package-version: 5.10.1",
      "x-stainless-runtime: node",
  };
}

// The one product whose provider needs a header set of its own on every turn. The wire's
// factory builds the provider; this wraps it so the row can say what its product adds without
// the wire having to know about it.
std::unique_ptr<pu::LLMProvider> MakeCodeBuddyProvider(const model::Backend& cfg,
                                                       std::shared_ptr<pu::http::HttpClient> http) {
  OpenAIProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  protocol.seed = cfg.seed;
  protocol.billing = model::GatewayForId(cfg.gateway).billing;
  const std::string conversation_id = CodeBuddyConversationId();
  protocol.extra_headers = [conversation_id] { return CodeBuddyHeaders(conversation_id); };
  return std::make_unique<OpenAIProvider>(std::move(protocol), std::move(http));
}

std::unique_ptr<pu::ModelLister> MakeCodeBuddyListing() {
  return std::make_unique<CodeBuddyModelLister>(CodeBuddyHeaders(CodeBuddyConversationId()));
}

std::vector<std::string> CodeBuddyListingHeaders() {
  return CodeBuddyHeaders(CodeBuddyConversationId());
}

}  // namespace

// One array per product. A wire owns its host and path, so two products on one protocol need an
// array each: they dial different addresses.
const std::array<model::WireVariant, 1> kOllamaWires = {{
    {
        .protocol = model::WireProtocol::kOllamaNative,
        .default_host = "http://localhost:11434",
        .endpoint_path = "/api/chat",
        .make_probe_body = Wire(model::WireProtocol::kOllamaNative).probe_body,
        .make_provider = Wire(model::WireProtocol::kOllamaNative).make_provider,
        .make_listing = Wire(model::WireProtocol::kOllamaNative).make_listing,
        .listing_headers = &NoListingHeaders,
        // Audio arrives as a message field on `/api/chat`; there is no transcription route.
        .transcription_path = {},
        .attachments = model::AttachmentWire::kOllamaNativeImages,
    },
}};

// The cloud service answers both this and the native route; this build claims the one whose
// catalogue the lister reads.
const std::array<model::WireVariant, 1> kOllamaCloudWires = {{
    {
        .protocol = model::WireProtocol::kChatCompletions,
        .default_host = "https://ollama.com/v1",
        .endpoint_path = "/chat/completions",
        .make_probe_body = Wire(model::WireProtocol::kChatCompletions).probe_body,
        .make_provider = Wire(model::WireProtocol::kChatCompletions).make_provider,
        .make_listing = Wire(model::WireProtocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kChatCompletionsBlocks,
    },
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
    {
        .protocol = model::WireProtocol::kChatCompletions,
        .default_host = "https://api.deepseek.com/v1",
        .endpoint_path = "/chat/completions",
        .make_probe_body = Wire(model::WireProtocol::kChatCompletions).probe_body,
        .make_provider = Wire(model::WireProtocol::kChatCompletions).make_provider,
        .make_listing = Wire(model::WireProtocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kChatCompletionsBlocks,
    },
}};

const std::array<model::WireVariant, 1> kNimWires = {{
    {
        .protocol = model::WireProtocol::kChatCompletions,
        .default_host = "https://integrate.api.nvidia.com/v1",
        .endpoint_path = "/chat/completions",
        .make_probe_body = Wire(model::WireProtocol::kChatCompletions).probe_body,
        .make_provider = Wire(model::WireProtocol::kChatCompletions).make_provider,
        .make_listing = Wire(model::WireProtocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kChatCompletionsBlocks,
    },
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
        .make_provider = &MakeCodeBuddyProvider,
        .make_listing = &MakeCodeBuddyListing,
        .listing_headers = &CodeBuddyListingHeaders,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kChatCompletionsBlocks,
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
    {
        .protocol = model::WireProtocol::kMessages,
        .default_host = "https://api.anthropic.com/v1",
        .endpoint_path = "/messages",
        .make_probe_body = Wire(model::WireProtocol::kMessages).probe_body,
        .make_provider = Wire(model::WireProtocol::kMessages).make_provider,
        .make_listing = Wire(model::WireProtocol::kMessages).make_listing,
        .listing_headers = Wire(model::WireProtocol::kMessages).listing_headers,
        .transcription_path = {},
        .attachments = model::AttachmentWire::kMessagesBlocks,
    },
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
    // product's name goes in front.
    model::Gateway{
        .id = model::GatewayId::kTencent,
        .name = "tencent",
        .api_key_env = "TENCENT_API_KEY",
        .billing = {model::BillingKind::kReported, "credit", "credits"},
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

bool CarriesWire(GatewayId id, WireProtocol protocol) {
  for (const WireVariant& wire : GatewayForId(id).wires) {
    if (wire.protocol == protocol) return true;
  }
  return false;
}

AttachmentWire GatewayAttachments(GatewayId id, WireProtocol protocol) {
  return WireFor(id, protocol).attachments;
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
