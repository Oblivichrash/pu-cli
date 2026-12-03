// SPDX-License-Identifier: GPL-3.0-only
#include "pu/model/gateway.hpp"

#include "pu/model/backend.hpp"
#include "pu/core/base.hpp"

#include "pu/llm/anthropic_provider.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/llm/ollama_provider.hpp"
#include "pu/llm/openai_provider.hpp"
#include "pu/llm/responses_provider.hpp"

#include <array>
#include <memory>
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

OpenAIProvider::Config OpenAIConfig(const model::Backend& cfg);

// Anthropic's config has no `seed`: this API does not accept one, and a field that would be
// silently dropped at the wire is not filled in here. Every other product does, so it is set
// by each caller rather than by this filler.
template <typename Config>
void FillProtocolConfig(Config& protocol, const model::Backend& cfg) {
  protocol.host = cfg.host;
  protocol.model = cfg.model;
  protocol.temperature = cfg.temperature;
  protocol.api_key = cfg.api_key.value_or("");
  protocol.thinking = cfg.thinking;
  protocol.top_p = cfg.top_p;
  protocol.stop = cfg.stop;
}

std::unique_ptr<pu::LLMProvider> MakeOllamaProvider(const model::Backend& cfg,
                                                    std::shared_ptr<pu::http::HttpClient> http) {
  OllamaProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.seed = cfg.seed;
  return std::make_unique<OllamaProvider>(std::move(protocol), std::move(http));
}

std::unique_ptr<pu::ModelLister> MakeOllamaListing() {
  return std::make_unique<OllamaModelLister>();
}

std::unique_ptr<pu::LLMProvider> MakeOpenAIProvider(const model::Backend& cfg,
                                                    std::shared_ptr<pu::http::HttpClient> http) {
  return std::make_unique<OpenAIProvider>(OpenAIConfig(cfg), std::move(http));
}

std::unique_ptr<pu::ModelLister> MakeOpenAIListing() {
  return std::make_unique<OpenAIModelLister>();
}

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

std::unique_ptr<pu::LLMProvider> MakeCodeBuddyProvider(const model::Backend& cfg,
                                                       std::shared_ptr<pu::http::HttpClient> http) {
  OpenAIProvider::Config protocol = OpenAIConfig(cfg);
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

std::vector<std::string> NoListingHeaders() { return {}; }

namespace {

// A one-turn probe body per wire. A probe asks the smallest question a product answers, and
// what that question looks like is the wire's, so each of these is the table's and not the
// prober's: a wire added to this table without one would be probed with another wire's body,
// which is a refusal the product never gave reported as a finding about the product.
std::string ProbeBodyJson(boost::json::value body) { return boost::json::serialize(body); }

boost::json::value ProbeMessages(std::string_view prompt) {
  return boost::json::array{
      boost::json::value{{"role", "user"}, {"content", std::string(prompt)}},
  };
}

// `choices[0].delta`, and the counts beside it.
std::string OpenAIProbeBody(const model::Backend& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"stream_options", {{"include_usage", true}}},
      {"messages", ProbeMessages(prompt)},
  });
}

// Ollama reads `messages` too, and its own stream carries the counts without being asked.
std::string OllamaProbeBody(const model::Backend& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"messages", ProbeMessages(prompt)},
  });
}

// The cap is a required field here, so a probe that left it out would be answered 400 and
// report a refusal about a request shape the provider never sends.
std::string AnthropicProbeBody(const model::Backend& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"max_tokens", 16},
      {"messages", ProbeMessages(prompt)},
  });
}

// A turn is a list of items, and the system prompt is a field rather than an item.
std::string ResponsesProbeBody(const model::Backend& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"input",
       boost::json::array{boost::json::value{
           {"type", "message"},
           {"role", "user"},
           {"content",
            boost::json::array{boost::json::value{{"type", "input_text"},
                                                  {"text", std::string(prompt)}}}},
       }}},
  });
}

}  // namespace

std::unique_ptr<pu::LLMProvider> MakeAnthropicProvider(const model::Backend& cfg,
                                                       std::shared_ptr<pu::http::HttpClient> http) {
  AnthropicProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  // This API states a cap that thinking must fit inside; the backend's own cap is that cap.
  // The backend's field is optional and this route's is required, so an absent one takes the
  // default the provider states rather than sending nothing to a route that refuses it.
  protocol.max_tokens = cfg.max_tokens.value_or(protocol.max_tokens);
  return std::make_unique<AnthropicProvider>(std::move(protocol), std::move(http));
}

std::unique_ptr<pu::ModelLister> MakeAnthropicListing() {
  return std::make_unique<AnthropicModelLister>();
}

std::unique_ptr<pu::LLMProvider> MakeOpenAIResponsesProvider(
    const model::Backend& cfg, std::shared_ptr<pu::http::HttpClient> http) {
  ResponsesProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens;
  protocol.response_schema = cfg.response_schema;
  protocol.billing = model::GatewayForId(cfg.gateway).billing;
  return std::make_unique<ResponsesProvider>(std::move(protocol), std::move(http));
}

std::unique_ptr<pu::ModelLister> MakeOpenAIResponsesListing() {
  // The catalogue is the product's and not the wire's, so the OpenAI lister reads it here too.
  return std::make_unique<OpenAIModelLister>();
}

// A catalogue read needs the version header every route requires. The key is not closed over
// here: `listing_headers` is a signature without an argument, and the key is already handed to
// the listing fetch separately, where the lister puts it under `x-api-key`.
std::vector<std::string> AnthropicListingHeaders() {
  return {std::string("anthropic-version: ") + AnthropicProvider::kApiVersion};
}

OpenAIProvider::Config OpenAIConfig(const model::Backend& cfg) {
  OpenAIProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.max_tokens = cfg.max_tokens;
  // A schema is a wire fact here rather than a protocol one: Ollama has no `response_format`,
  // so it is filled in for the products that do rather than in the filler both share.
  protocol.response_schema = cfg.response_schema;
  protocol.seed = cfg.seed;
  // How this product prices a call is the product's own fact, and the provider is the one
  // reading the answer: it is told here rather than guessing from the wire.
  protocol.billing = model::GatewayForId(cfg.gateway).billing;
  return protocol;
}

// A product that speaks the OpenAI wire format and needs nothing of its own: the three
// factories are the protocol's, and the entry differs from its siblings in the id, the name,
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
      .make_probe_body = &OpenAIProbeBody,
      .make_provider = &MakeOpenAIProvider,
      .make_listing = &MakeOpenAIListing,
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
        .make_probe_body = &OllamaProbeBody,
        .make_provider = &MakeOllamaProvider,
        .make_listing = &MakeOllamaListing,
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
        .make_probe_body = &OpenAIProbeBody,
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
        .make_probe_body = &AnthropicProbeBody,
        .make_provider = &MakeAnthropicProvider,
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
        .make_probe_body = &ResponsesProbeBody,
        .make_provider = &MakeOpenAIResponsesProvider,
        .make_listing = &MakeOpenAIResponsesListing,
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
        .make_probe_body = &AnthropicProbeBody,
        .make_provider = &MakeAnthropicProvider,
        .make_listing = &MakeAnthropicListing,
        .listing_headers = &AnthropicListingHeaders,
        .transcription_path = {},
        // The one wire with a document block: a picture and a file both arrive.
        .attachments = model::AttachmentWire::kAnthropicBlocks,
    },
};

std::span<const model::Gateway> Table() { return kGateways; }

}  // namespace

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
