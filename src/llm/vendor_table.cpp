// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/error.hpp"
#include "pu/llm/error.hpp"
#include "pu/core/uuid.hpp"
#include <system_error>
#include "pu/model/vendor.hpp"

#include "pu/model/model_binding.hpp"


#include "pu/llm/model_listing.hpp"
#include "llm/openai_protocol.hpp"
#include "pu/llm/protocol_spec.hpp"

#include <array>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pu::llm {

// What the endpoint object may carry beyond the keys every endpoint has: a level
// for the routes that name one, a token budget for the one that takes a budget.
constexpr std::string_view kLevelKey[] = {"thinking"};
constexpr std::string_view kBudgetKey[] = {"thinking_budget"};

constexpr std::string_view kOllamaEfforts[] = {
    "none", "minimal", "low", "medium", "high", "xhigh", "ultra", "max",
};
constexpr std::string_view kNvidiaEfforts[] = {
    "none", "minimal", "low", "medium", "high", "xhigh", "max",
};
constexpr std::string_view kCloudEfforts[] = {
    "none", "minimal", "low", "medium", "high", "xhigh", "ultra", "max",
};

namespace {

const ProtocolSpec& Spec(model::Protocol protocol) {
  return ProtocolSpecs()[static_cast<std::size_t>(protocol)];
}

std::vector<std::string> NoListingHeaders() { return {}; }
std::vector<std::string> Words(std::span<const std::string_view> source) {
  std::vector<std::string> out;
  out.reserve(source.size());
  for (const std::string_view word : source) out.emplace_back(word);
  return out;
}

std::vector<std::string> OllamaEfforts() { return Words(kOllamaEfforts); }
std::vector<std::string> NvidiaEfforts() { return Words(kNvidiaEfforts); }
std::vector<std::string> CloudEfforts() { return Words(kCloudEfforts); }

model::RouteSpec ListedRoute(model::Protocol protocol, std::string_view default_address,
                            std::span<const std::string_view> keys = {},
                            std::vector<std::string> (*effort_names)() = nullptr) {
  const ProtocolSpec& shape = Spec(protocol);
  return model::RouteSpec{
      .protocol = protocol,
      .default_address = default_address,
      .make_listing = shape.make_listing,
      .listing_headers = shape.listing_headers,
      .transcription_path = {},
      .attachments = shape.attachments,
      .keys = keys,
      .effort_names = effort_names,
  };
}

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

std::vector<std::string> TencentListingHeaders() {
  std::vector<std::string> headers;
  for (const std::string_view line : kTencentRequestHeaders) headers.emplace_back(line);
  const std::vector<std::string> turn = TencentTurnHeaders(uuid::Generate());
  headers.insert(headers.end(), turn.begin(), turn.end());
  return headers;
}

std::unique_ptr<pu::llm::ModelLister> MakeTencentListing() {
  return std::make_unique<TencentModelLister>(TencentListingHeaders());
}

}  // namespace

constexpr std::span<const std::string_view> KeysFor(model::Protocol protocol) {
  return protocol == model::Protocol::kMessages
             ? std::span<const std::string_view>(kBudgetKey)
             : std::span<const std::string_view>(kLevelKey);
}

const std::array<model::RouteSpec, 1> kOllamaRoutes = {{
    ListedRoute(model::Protocol::kOllamaNative, "http://localhost:11434", kLevelKey,
                OllamaEfforts),
}};

const std::array<model::RouteSpec, 1> kOllamaCloudRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://ollama.com/v1", kLevelKey,
                CloudEfforts),
}};

const std::array<model::RouteSpec, 2> kOpenAIRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_address = "https://api.openai.com/v1",
        .make_listing = Spec(model::Protocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = Spec(model::Protocol::kChatCompletions).attachments,
        .keys = kLevelKey,
        .effort_names = CloudEfforts,
    },
    {
        .protocol = model::Protocol::kResponses,
        .default_address = "https://api.openai.com/v1",
        .make_listing = Spec(model::Protocol::kResponses).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = {},
        .attachments = Spec(model::Protocol::kResponses).attachments,
        .keys = kLevelKey,
        .effort_names = CloudEfforts,
    },
}};

const std::array<model::RouteSpec, 1> kDeepSeekRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://api.deepseek.com/v1", kLevelKey,
                CloudEfforts),
}};

const std::array<model::RouteSpec, 2> kNimRoutes = {{
    ListedRoute(model::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
                kLevelKey, NvidiaEfforts),
    ListedRoute(model::Protocol::kResponses, "https://integrate.api.nvidia.com/v1", kLevelKey,
                NvidiaEfforts),
}};

const std::array<model::RouteSpec, 1> kTencentRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_address = "https://www.workbuddy.cn/v2",
        .make_listing = &MakeTencentListing,
        .listing_headers = &TencentListingHeaders,
        .transcription_path = {},
        .attachments = Spec(model::Protocol::kChatCompletions).attachments,
        .static_headers = kTencentRequestHeaders,
        .per_turn_headers = &TencentTurnHeaders,
        .billing = {model::BillingKind::kReported, "credit", "credits"},
        .keys = kLevelKey,
        .workbuddy_payload = true,
        .effort_names = CloudEfforts,
    },
}};

const std::array<model::RouteSpec, 1> kLlamaRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_address = "http://localhost:8080/v1",
        .make_listing = Spec(model::Protocol::kChatCompletions).make_listing,
        .listing_headers = &NoListingHeaders,
        .transcription_path = "/audio/transcriptions",
        .attachments = Spec(model::Protocol::kChatCompletions).attachments,
        .keys = kLevelKey,
        .effort_names = CloudEfforts,
    },
}};

const std::array<model::RouteSpec, 1> kAnthropicRoutes = {{
    ListedRoute(model::Protocol::kMessages, "https://api.anthropic.com/v1", kBudgetKey),
}};

const std::array<model::Vendor, 8> kVendors = {
    model::Vendor{
        .id = model::VendorId::kOllama,
        .name = "ollama",
        .api_key_env = "OLLAMA_API_KEY",
        .key_required = false,
        .routes = kOllamaRoutes,
    },
    model::Vendor{
        .id = model::VendorId::kOllamaCloud,
        .name = "ollama-cloud",
        .api_key_env = "OLLAMA_API_KEY",
        .routes = kOllamaCloudRoutes,
    },
    model::Vendor{
        .id = model::VendorId::kOpenAI,
        .name = "openai",
        .api_key_env = "OPENAI_API_KEY",
        .routes = kOpenAIRoutes,
    },
    model::Vendor{
        .id = model::VendorId::kDeepSeek,
        .name = "deepseek",
        .api_key_env = "DEEPSEEK_API_KEY",
        .routes = kDeepSeekRoutes,
    },
    model::Vendor{
        .id = model::VendorId::kNim,
        .name = "nvidia",
        .api_key_env = "NVIDIA_API_KEY",
        .routes = kNimRoutes,
    },
    model::Vendor{
        .id = model::VendorId::kTencent,
        .name = "tencent",
        .api_key_env = "TENCENT_API_KEY",
        .prefixes_agent_name = true,
        .routes = kTencentRoutes,
    },
    model::Vendor{
        .id = model::VendorId::kLlamaCpp,
        .name = "llamacpp",
        .api_key_env = "LLAMA_API_KEY",
        .key_required = false,
        .routes = kLlamaRoutes,
    },
    model::Vendor{
        .id = model::VendorId::kAnthropic,
        .name = "anthropic",
        .api_key_env = "ANTHROPIC_API_KEY",
        .routes = kAnthropicRoutes,
    },
};

std::span<const model::Vendor> Table() { return kVendors; }

std::span<const model::Vendor> Rows() { return Table(); }

}  // namespace pu::llm

namespace pu::model {

std::span<const Vendor> Vendors() { return llm::Rows(); }

const Vendor* FindVendor(std::string_view name) {
  for (const Vendor& vendor : Vendors()) {
    if (vendor.name == name) return &vendor;
  }
  return nullptr;
}

const Vendor& VendorForId(VendorId id) {
  for (const Vendor& vendor : Vendors()) {
    if (vendor.id == id) return vendor;
  }
  throw std::system_error{config::errc::invalid_config, "No vendor answers for " + std::to_string(static_cast<int>(id))};
}

std::vector<std::string> RouteEffortNames(VendorId id, Protocol protocol) {
  const RouteSpec& route = EffectiveRoute(id, protocol);
  return route.effort_names ? route.effort_names() : std::vector<std::string>{};
}

const RouteSpec& RouteSpecFor(VendorId id, std::optional<Protocol> protocol) {
  const std::span<const RouteSpec> protocols = VendorForId(id).routes;
  if (protocol.has_value()) {
    for (const RouteSpec& route : protocols) {
      if (route.protocol == *protocol) return route;
    }
  }
  return protocols.front();
}

const RouteSpec& EffectiveRoute(VendorId id, Protocol protocol) {
  const RouteSpec& listed = RouteSpecFor(id, protocol);
  if (listed.protocol == protocol) return listed;

  // One slot per vendor and protocol: a vendor whose row lists only one route
  // still needs its own assembled copy of another, with its own keys.
  static std::array<std::array<std::optional<RouteSpec>, static_cast<std::size_t>(kProtocolCount)>,
                    static_cast<std::size_t>(pu::llm::kVendors.size())>
      derived;
  std::optional<RouteSpec>& slot =
      derived[static_cast<std::size_t>(id)][static_cast<std::size_t>(protocol)];
  if (!slot.has_value()) {
    const Vendor& vendor = VendorForId(id);
    const RouteSpec& first = vendor.routes.front();
    slot = RouteSpec{
        .protocol = protocol,
        .default_address = first.default_address,
        .make_listing = first.make_listing,
        .listing_headers = first.listing_headers,
        .transcription_path = {},
        .attachments = llm::ProtocolSpecs()[static_cast<std::size_t>(protocol)].attachments,
        .static_headers = first.static_headers,
        .per_turn_headers = first.per_turn_headers,
        .billing = first.billing,
        .keys = llm::KeysFor(protocol),
        .effort_names = protocol == model::Protocol::kOllamaNative ? llm::OllamaEfforts : nullptr,
    };
  }
  return *slot;
}


bool CarriesProtocol(VendorId id, Protocol protocol) {
  for (const RouteSpec& route : VendorForId(id).routes) {
    if (route.protocol == protocol) return true;
  }
  return false;
}

AttachmentFormat RouteAttachments(VendorId id, Protocol protocol) {
  return EffectiveRoute(id, protocol).attachments;
}

std::string VendorsTakingFiles() {
  std::string names;
  for (const Vendor& vendor : Vendors()) {
    bool takes_files = false;
    for (const RouteSpec& protocol : vendor.routes) {
      if (protocol.attachments == AttachmentFormat::kMessagesBlocks) takes_files = true;
    }
    if (!takes_files) continue;
    if (!names.empty()) names += " or ";
    names += vendor.name;
  }
  return names;
}

}  // namespace pu::model
