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

// A product that speaks the OpenAI wire format and needs nothing of its own: the three
// factories are the wire's, and the entry differs from its siblings in the id, the name,
// the host, the key variable and whether a key is required at all.
model::Gateway OpenAiProduct(model::GatewayId id, std::string_view name, std::string_view host,
                             std::string_view key_env, std::string_view transcription_path = {},
                             bool key_required = true) {
  return model::Gateway{
      .id = id,
      .name = name,
      .default_host = host,
      .api_key_env = key_env,
      .key_required = key_required,
      .protocol = model::WireProtocol::kOpenAI,
      .endpoint_path = "/chat/completions",
      .make_probe_body = Wire(model::WireProtocol::kOpenAI).probe_body,
      .make_provider = Wire(model::WireProtocol::kOpenAI).make_provider,
      .make_listing = Wire(model::WireProtocol::kOpenAI).make_listing,
      .listing_headers = &NoListingHeaders,
      .transcription_path = transcription_path,
      .attachments = model::AttachmentWire::kOpenAIContentBlocks,
  };
}

// The table, one row per product. A row that needs its own factories or headers is written
// out in full below rather than forced through the helper above.
const std::array<model::Gateway, 10> kGateways = {
    model::Gateway{
        .id = model::GatewayId::kOllama,
        .name = "ollama",
        .default_host = "http://localhost:11434",
        // Every row names a variable, so `OLLAMA_API_KEY` reaches a daemon behind a proxy that
        // authenticates; `key_required` is what says the daemon itself usually does not ask.
        .api_key_env = "OLLAMA_API_KEY",
        .key_required = false,
        .protocol = model::WireProtocol::kOllama,
        .endpoint_path = "/api/chat",
        .make_probe_body = Wire(model::WireProtocol::kOllama).probe_body,
        .make_provider = Wire(model::WireProtocol::kOllama).make_provider,
        .make_listing = Wire(model::WireProtocol::kOllama).make_listing,
        .listing_headers = &NoListingHeaders,
        // Ollama hears audio through `/api/chat` itself, as a message field; it has no
        // transcription route to point this at.
        .transcription_path = {},
        // Pictures ride beside the words; a file has nowhere to go on this wire.
        .attachments = model::AttachmentWire::kOllamaImages,
    },
    // The cloud service answers both wires: `/api/tags` describes each model in more detail and
    // `/v1/models` is the OpenAI route. This row is the OpenAI one. The native route is not a
    // gateway here — nothing in this build claims it, and a name a table does not carry is
    // refused at load.
    OpenAiProduct(model::GatewayId::kOllamaCloud, "ollama-cloud", "https://ollama.com/v1",
                  "OLLAMA_API_KEY"),
    OpenAiProduct(model::GatewayId::kOpenAI, "openai", "https://api.openai.com/v1",
                  "OPENAI_API_KEY"),
    OpenAiProduct(model::GatewayId::kDeepSeek, "deepseek", "https://api.deepseek.com/v1",
                  "DEEPSEEK_API_KEY"),
    OpenAiProduct(model::GatewayId::kNim, "nvidia", "https://integrate.api.nvidia.com/v1",
                  "NVIDIA_API_KEY"),
    model::Gateway{
        .id = model::GatewayId::kTencent,
        .name = "tencent",
        .default_host = "https://copilot.tencent.com/v2",
        .api_key_env = "TENCENT_API_KEY",
        .protocol = model::WireProtocol::kOpenAI,
        .endpoint_path = "/chat/completions",
        .make_probe_body = Wire(model::WireProtocol::kOpenAI).probe_body,
        .make_provider = &MakeCodeBuddyProvider,
        .make_listing = &MakeCodeBuddyListing,
        .listing_headers = &CodeBuddyListingHeaders,
        // The one product that says what a call cost. `credit` is the amount of this call,
        // not an account balance, and it is denominated in the product's own credits.
        .billing = {model::BillingKind::kReported, "credit", "credits"},
        // A catalogue id here is unique inside this proxy, not across products, so the
        // product's name goes in front of it.
        .prefixes_agent_name = true,
        .transcription_path = {},
        // CodeBuddy answers the OpenAI content-block shape, so a picture arrives and a file
        // does not: its catalogue advertises pictures per model and has no document block.
        .attachments = model::AttachmentWire::kOpenAIContentBlocks,
    },
    // The same product on its other wire. CodeBuddy serves the Anthropic protocol at
    // `/v1/messages` for its own models -- there are no Claude ids behind it -- and that route
    // is the one that carries a `document` block, so a file reaches this product only here.
    //
    // The two rows differ in more than the path: this route reads the key from `x-api-key`
    // and wants a version header, while the row above sends a bearer, and this one accepts a
    // turn with no `max_tokens` where the protocol's cap is a required field elsewhere. It
    // also needs none of the CLI headers the row above sends, which were probed away rather
    // than assumed.
    //
    // The catalogue is the product's, not the wire's: `/v3/config` is the only place it is
    // served, so this row lists with the same lister the row above does.
    model::Gateway{
        .id = model::GatewayId::kTencentMessages,
        .name = "tencent-messages",
        .default_host = "https://copilot.tencent.com/v1",
        .api_key_env = "TENCENT_API_KEY",
        .protocol = model::WireProtocol::kAnthropic,
        .endpoint_path = "/messages",
        .make_probe_body = Wire(model::WireProtocol::kAnthropic).probe_body,
        .make_provider = Wire(model::WireProtocol::kAnthropic).make_provider,
        .make_listing = &MakeCodeBuddyListing,
        .listing_headers = &CodeBuddyListingHeaders,
        .billing = {model::BillingKind::kReported, "credit", "credits"},
        .prefixes_agent_name = true,
        .transcription_path = {},
        // The wire with a document block, which is the reason this row exists.
        .attachments = model::AttachmentWire::kAnthropicBlocks,
    },
    // The Responses wire the same product answers is its own row below rather than a switch on
    // this one: a turn is built as items there and read as typed events, so one row answering
    // both would make every reader branch on which it got.
    model::Gateway{
        .id = model::GatewayId::kOpenAIResponses,
        .name = "openai-responses",
        .default_host = "https://api.openai.com/v1",
        .api_key_env = "OPENAI_API_KEY",
        .protocol = model::WireProtocol::kResponses,
        .endpoint_path = "/responses",
        .make_probe_body = Wire(model::WireProtocol::kResponses).probe_body,
        .make_provider = Wire(model::WireProtocol::kResponses).make_provider,
        .make_listing = Wire(model::WireProtocol::kResponses).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        // A picture arrives and a file does not: this wire has an `input_image` item and no
        // document item, which is the same answer the chat wire gives for the same reason.
        .attachments = model::AttachmentWire::kOpenAIContentBlocks,
    },
    // A llama.cpp server speaks the OpenAI wire at the paths this table already dials, so it is
    // the helper's shape. The default host carries the `/v1` the endpoint path is appended to.
    // The Anthropic route the same server answers is deliberately not this row: a local model
    // wants neither the version header nor the required `max_tokens` that route's provider
    // sends. Its key is optional for the reason in the row above -- `--api-key` exists and most
    // copies of the server are started without it.
    //
    // It is also the one row here that transcribes: `/v1/audio/transcriptions` takes an upload
    // and answers text, converting it to an `input_audio` chat turn on the way. That route
    // exists only where a multimodal projector is loaded, so finding the path is not a promise
    // the model behind it can hear a thing.
    OpenAiProduct(model::GatewayId::kLlamaCpp, "llamacpp", "http://localhost:8080/v1",
                  "LLAMA_API_KEY", "/audio/transcriptions", false),
    // The one row here whose wire format is not OpenAI's, and the one whose content is a
    // block list rather than a string. It is a full entry rather than a helper call for that
    // reason: the host, the path, the version header and the shape are all its own.
    model::Gateway{
        .id = model::GatewayId::kAnthropic,
        .name = "anthropic",
        .default_host = "https://api.anthropic.com/v1",
        .api_key_env = "ANTHROPIC_API_KEY",
        .protocol = model::WireProtocol::kAnthropic,
        .endpoint_path = "/messages",
        .make_probe_body = Wire(model::WireProtocol::kAnthropic).probe_body,
        .make_provider = Wire(model::WireProtocol::kAnthropic).make_provider,
        .make_listing = Wire(model::WireProtocol::kAnthropic).make_listing,
        .listing_headers = Wire(model::WireProtocol::kAnthropic).listing_headers,
        .transcription_path = {},
        // The one wire with a document block: a picture and a file both arrive.
        .attachments = model::AttachmentWire::kAnthropicBlocks,
    },
};

std::span<const model::Gateway> Table() { return kGateways; }

std::span<const model::Gateway> Rows() { return Table(); }

}  // namespace pu::llm

// The lookup half, defined where a caller below `llm` can reach it. The table is a local of
// this file, so nothing here is a static initialisation: `Installed()` is filled by
// `InstallGatewayTable` at the program's entry point, and before that a lookup falls back to
// the rows this file owns, which are always built.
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

AttachmentWire GatewayAttachments(GatewayId id) { return GatewayForId(id).attachments; }

std::string GatewaysTakingFiles() {
  std::string names;
  for (const Gateway& gateway : Gateways()) {
    // The same rule the projection applies: the block-list wire that has a `document` block is
    // the one a file can travel on, so this asks the column rather than naming a product.
    if (gateway.attachments != AttachmentWire::kAnthropicBlocks) continue;
    if (!names.empty()) names += " or ";
    names += gateway.name;
  }
  return names;
}

}  // namespace pu::model
