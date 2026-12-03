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

// A stored agents.json names one of these, and the spelling is what the file carries. One
// value is one product: `openai` and `deepseek` speak the same protocol and are still two
// entries, because a host is a property of the product rather than of the caller.
enum class GatewayId {
  kOllama,
  kOllamaCloud,
  kOpenAI,
  kDeepSeek,
  kNim,
  // The product, not the CLI it fronts: two rows below name its two wires, and a value named
  // after one of its clients would say which client a row belongs to when nothing here does.
  kTencent,
  kTencentMessages,
  kAnthropic,
  kLlamaCpp,
  // The same product as `kOpenAI` on its other wire. Two rows rather than one switch: the path,
  // the request shape, the event names and where the counts live all differ, so a row that
  // answered both would make every reader branch on which one it got.
  kOpenAIResponses,
};

std::string DefaultHostFor(GatewayId id);

// The wire format a product speaks. Two products sharing one protocol share its factories
// and its reply shape, and differ in host, headers and catalogue. A value, not a string:
// every reader of a protocol asks which one it is, and a spelling only ever goes wrong at
// run time.
enum class WireProtocol {
  // `choices[0].delta` carries the reply, `usage` the counts.
  kOpenAI,
  // `message` is the reply, and the counts sit beside `done` on the frame itself.
  kOllama,
  // Blocks arrive as `content_block_delta` events named by the frame's `event:`, and the
  // counts are split across `message_start` and `message_delta`.
  kAnthropic,
  // A list of typed events (`response.output_text.delta`, `response.completed`) whose `type`
  // field names each one, and a request whose turn is a list of *items* rather than of
  // messages. Not the OpenAI wire with a different path: the shapes differ, not the names.
  kResponses,
};

// The path a chat turn is posted to, from the gateway table.
std::string_view GatewayEndpointPath(GatewayId id);

// The path audio is posted to be turned into text, empty for a gateway that offers no such
// route. A caller asks this rather than asking whether the gateway is `llamacpp`: which
// products transcribe is the table's answer, and a caller that restates it is a second copy
// of a row. Finding a path is not a promise either — the server answers the route only while
// a model with an audio projector is loaded.
std::string_view GatewayTranscriptionPath(GatewayId id);

const char* GatewayName(GatewayId id);
std::string GatewayNames();

std::optional<GatewayId> ParseGatewayId(std::string_view name);

// The variable a gateway's key is read from when the config names none. Every row names one.
std::string_view ApiKeyEnvFor(GatewayId id);

// That variable's value, or nullopt when it is unset or empty. The one place a key is read from
// the environment, so a caller cannot interpret the variable name as a second question.
std::optional<std::string> ApiKeyFromEnvironment(GatewayId id);

// Whether a turn against this gateway cannot succeed without a key. False for a server a
// reader runs themselves, where the key is a flag they may or may not have passed.
bool GatewayKeyRequired(GatewayId id);

// How a product prices a call. A product fact, not a protocol fact: `deepseek` and
// `codebuddy` speak the same wire and only one of them reports a price.
enum class BillingKind {
  // The product says nothing about what a call costs. Absent is not free: a gateway that
  // prices nothing and one that prices a call at zero are different answers, and only this
  // value can tell them apart.
  kNone,
  // The product reports what this call cost, in its own unit. The number is kept as sent;
  // comparing two products' numbers would be comparing two different currencies.
  kReported,
};

struct Billing {
  BillingKind kind = BillingKind::kNone;
  // The field under `usage` that carries it. Empty for a gateway that reports none.
  std::string_view field;
  // What the number is in, as the product names it: "credits" today. No conversion is done
  // with it — it exists so a reader can tell one product's unit from another's.
  std::string_view unit;
};

// How a product spells an attachment on the wire. A product fact, not a protocol one: two
// gateways that speak the same wire format can differ, and one that takes no attachment at all
// says so rather than being indistinguishable from one whose wire happens to match a sibling's.
enum class AttachmentWire {
  // This product takes no attachment. A turn that carries one is refused, and the refusal names
  // the gateways that would have taken it.
  kNone,
  // A content-block list: `{"type":"image_url","image_url":{"url":"data:..."}}` for a picture,
  // and a text block for anything else, since this wire has no document block.
  kOpenAIContentBlocks,
  // Anthropic's block list: `image` blocks with a base64 source, `document` blocks for a file.
  kAnthropicBlocks,
  // Ollama: the words stay a string and pictures ride beside them in `images`. A file has
  // nowhere to go, so a conversation that carries one is refused rather than trimmed.
  kOllamaImages,
};

// How a gateway spells an attachment, read from its table row. A product fact rather than a
// protocol one: two gateways on the same wire can differ, and a caller that asked "is it
// OpenAI?" to decide whether to offer a file would be reading a proxy for the answer.
AttachmentWire GatewayAttachments(GatewayId id);

// The names of the gateways whose row takes a file, for a refusal that would otherwise leave
// the reader to discover it by trying each one. Empty when no row takes one.
std::string GatewaysTakingFiles();

// One gateway is one product, not one protocol: it names the vendor's endpoint, and it
// carries the product-level facts a protocol cannot know — the default host, the
// catalogue's shape, and how that product bills (one reports `credit`, another reports
// nothing at all). Two vendors that both speak OpenAI's wire format are still two
// gateways.
struct Gateway {
  GatewayId id;
  std::string_view name;
  std::string_view default_host;
  // The environment variable a turn reads its key from when the config names none. Every row
  // names one, so a key reaches any gateway the same way; a probe of one gateway is then one
  // word on the command line.
  std::string_view api_key_env;
  // Whether a turn cannot succeed without a key. Every row reads a variable -- the two are not
  // the same question, and answering them with one field made a server that wants a key
  // unreachable because its product was assumed not to want one. A product that authenticates
  // says so here: the wizard refuses to write a file for one and `check` warns about it. A
  // server a reader runs themselves may have been started with a key or without -- `llama.cpp`
  // has `--api-key`, most copies do not pass it, and an ollama daemon sits behind a proxy that
  // authenticates just as often -- so this is false there and a blank answer is a valid file
  // rather than a mistake to catch.
  bool key_required = true;
  // The wire format this product speaks. Two products sharing a protocol share its
  // factories and its reply shape; they differ in host, headers and catalogue.
  WireProtocol protocol;
  // The path a chat turn is posted to. One fact per gateway, so a caller that posts
  // without a provider (the probe) reads it here rather than restating the providers'.
  std::string_view endpoint_path;
  // The body a one-turn probe posts to that path, built from the backend and the one word to
  // send. A probe has no provider to ask, so a body it hard-codes is a second copy of the row —
  // and a copy that is wrong for every wire somebody forgot, which is a probe reporting a
  // refusal the product never gave. The factories below build a turn; this builds only what
  // measures one.
  std::string (*make_probe_body)(const Backend&, std::string_view prompt);
  std::unique_ptr<pu::LLMProvider> (*make_provider)(const Backend&,
                                                    std::shared_ptr<pu::http::HttpClient>);
  std::unique_ptr<pu::ModelLister> (*make_listing)();
  // The headers a listing read carries beyond the bearer token, empty for a gateway that
  // needs none. A probe reads the same endpoint as the lister, so it reads them here rather
  // than restating them.
  std::vector<std::string> (*listing_headers)();
  // How a call's price arrives, or that none does. A gateway that prices a call fills this
  // in; one that says nothing leaves it `kNone`.
  Billing billing{};
  // Whether a catalogue id is this product's name for it rather than the model's own name.
  // An id behind a proxy is only unique within that proxy, so the product's name goes in
  // front of it; a vendor's own API is the one place the id is globally meaningful, and it is
  // left alone. Both were a comparison on the gateway's spelling before this field existed,
  // which put one product's presentation rule in the layer that reads every one.
  bool prefixes_agent_name = false;
  // The path audio is sent to be turned into text, empty for a gateway that offers no such
  // route. A fact about the product, like the endpoint path above and read the same way: a
  // caller asks a gateway whether it transcribes rather than asking whether it is `llamacpp`.
  // `llama.cpp` is the one product here that answers it, and it answers it only from a model
  // loaded with an audio projector — a fact about the model, which is why the answer can
  // still be a refusal once the path is found.
  std::string_view transcription_path;
  // How this product spells an attachment, `kNone` for one that takes none. A product fact
  // rather than a protocol one: two gateways on the same wire can differ here, and a page that
  // asked "is it OpenAI?" to decide whether to offer a file would be reading a proxy for the
  // answer instead of the answer.
  AttachmentWire attachments = AttachmentWire::kNone;
};

// The rows are written where the factories they name are visible — `llm/gateway_table.cpp` —
// and installed through `InstallGatewayTable` before anything looks a gateway up. A program
// does that once, from its own entry point, and the reader below then has a table to read.
void InstallGatewayTable();

// Adding a gateway is a line in the table in src/llm/gateway_table.cpp. There is no file per
// gateway: the table holds every one, which is what keeps a gateway's name, host and
// provider in one place instead of one place each.
std::span<const Gateway> Gateways();

const Gateway* FindGateway(std::string_view name);

const Gateway& GatewayForId(GatewayId id);

}  // namespace pu::model
