// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/content.hpp"
#include <boost/json.hpp>

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>


#include "pu/core/auth.hpp"
#include "pu/llm/llm_provider.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/products/route_adapter.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/products/product.hpp"

namespace pu::http {
class HttpClient;
}

namespace pu::llm {

struct ReplyShape {
  std::span<const std::string_view> containers{};
  std::string_view list{};
  std::string_view whole{};
  std::span<const std::string_view> either{};
  std::string_view deepening{};
};

struct ProtocolCapabilities {
  bool streaming = false;
  bool tool_calls = false;
  bool image_input = false;
  bool file_input = false;
  bool structured_output = false;
  bool reasoning = false;
  bool usage = false;
  bool server_state = false;
  llm::ToolArgumentsEncoding tool_arguments = llm::ToolArgumentsEncoding::kJsonObject;
  // Tool schema format on the wire: kFunction wraps parameters under "function",
  // kInputSchema names the field "input_schema" without a wrapper, kFlat emits
  // a flat object with type/name/description/parameters at top level.
  enum class ToolSchemaFormat { kFunction, kInputSchema, kFlat };
  ToolSchemaFormat tool_schema_format = ToolSchemaFormat::kFunction;
};

struct ProtocolSpec {
  products::Protocol protocol;
  std::string_view name;
  std::string_view endpoint_path;
  core::AuthSpec auth;
  ProtocolCapabilities capabilities;
  ReplyShape reply;
  // How this protocol encodes reasoning on the wire. Declared per protocol so
  // BuildRequest does not hard-code per-protocol if/else branches.
  struct ReasoningWire {
    // Wire field name for kEffort; empty means this protocol does not carry reasoning effort.
    std::string_view effort_field{};
    // Encoding of the kEffort value.
    enum class EffortEncoding {
      kNativeWord,   // send native_word as the field value
      kFalseForOff,  // send false for kOff, native_word otherwise
      kObjectEffort, // send {"effort": native_word} as the field value
    };
    EffortEncoding effort_encoding = EffortEncoding::kNativeWord;
    // Whether this protocol carries a reasoning budget (kBudget).
    // False means kBudget throws not_supported.
    bool supports_budget = false;
  };
  ReasoningWire reasoning_wire{};
  // Where the system prompt goes on the wire: kInMessages puts it as a message
  // block, kTopLevel sends a top-level "system" field, kInstructions sends a
  // top-level "instructions" field.
  enum class SystemPromptLocation { kInMessages, kTopLevel, kInstructions };
  SystemPromptLocation system_prompt_location = SystemPromptLocation::kInMessages;
  // Wire field names for common sampling parameters, when they differ from the
  // canonical names used in ModelBinding.
  std::string_view max_tokens_field = "max_tokens";
  std::string_view stop_field = "stop";
  std::string (*probe_body)(const products::ModelBinding&, std::string_view prompt);
  std::unique_ptr<LLMProvider> (*make_provider)(const products::ModelBinding&,
                                                std::shared_ptr<http::HttpClient>,
                                                products::ProviderContext);
};

const ProtocolSpec& ChatCompletionsSpec();
const ProtocolSpec& OllamaNativeSpec();
const ProtocolSpec& MessagesSpec();
const ProtocolSpec& ResponsesSpec();

std::span<const ProtocolSpec> ProtocolSpecs();

inline const ProtocolSpec& ProtocolSpecFor(products::Protocol protocol) {
  return ProtocolSpecs()[static_cast<std::size_t>(protocol)];
}

// The shape a route speaks: the path it is reached at, the provider it is
// answered by, the probe body it takes and the attachments it carries are the
// protocol's, and a route that copied them could disagree with it.
inline const ProtocolSpec& ShapeOf(const products::RouteSpec& route) {
  return ProtocolSpecs()[static_cast<std::size_t>(route.protocol)];
}

inline bool SupportsServerState(const products::RouteSpec& route) {
  return route.server_state.value_or(
      ProtocolSpecs()[static_cast<std::size_t>(route.protocol)].capabilities.server_state);
}

inline core::AuthSpec AuthFor(const products::RouteSpec& route) {
  return route.auth.value_or(ProtocolSpecs()[static_cast<std::size_t>(route.protocol)].auth);
}

inline core::AuthSpec AuthFor(const products::ModelBinding& endpoint) {
  return AuthFor(endpoint.Route());
}

std::string ProbeBodyJson(boost::json::value body);
boost::json::value ProbeMessages(std::string_view prompt);

// Reads the price a product reports: the field and unit come from `Product::billing`
// (see docs/providers.md#usage-and-billing). A product that names no field, or a field
// that is not a number, leaves the turn unpriced.
void ReadReportedCost(const boost::json::value& usage, const products::Billing& billing,
                      TokenUsage& counted);

template <typename Config>
void FillProtocolConfig(Config& protocol, const products::ModelBinding& cfg,
                        const products::ProviderContext& context) {
  protocol.protocol = cfg.protocol;
  protocol.address = cfg.address;
  protocol.auth = AuthFor(cfg.Route());
  protocol.request_style = context.route->MakeRequestStyle(uuid::Generate());
  protocol.model = cfg.model;
  if (cfg.temperature) protocol.temperature = *cfg.temperature;
  protocol.api_key = cfg.api_key.value_or("");
  protocol.reasoning = context.reasoning;
  protocol.top_p = cfg.top_p;
  protocol.stop = cfg.stop;
  // Which reported field prices a turn, and in what unit, is a product fact
  // (see docs/providers.md#usage-and-billing). Filling it here is what makes every
  // protocol a product offers read the price its product names, rather than each spec
  // remembering to copy it.
  if constexpr (requires { protocol.billing; }) {
    protocol.billing = products::ProductBilling(cfg.product);
  }
}

}  // namespace pu::llm
