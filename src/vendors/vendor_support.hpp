// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/llm/protocol_spec.hpp"
#include "pu/model/vendor.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pu::vendors {

inline constexpr std::size_t kVendorCount = 8;

inline constexpr std::string_view kLevelKey[] = {"thinking"};
inline constexpr std::string_view kBudgetKey[] = {"thinking_budget"};

inline constexpr std::string_view kOllamaEfforts[] = {
    "none", "minimal", "low", "medium", "high", "xhigh", "ultra", "max",
};
inline constexpr std::string_view kNvidiaEfforts[] = {
    "none", "minimal", "low", "medium", "high", "xhigh", "max",
};
inline constexpr std::string_view kCloudEfforts[] = {
    "none", "minimal", "low", "medium", "high", "xhigh", "ultra", "max",
};

inline constexpr std::span<const std::string_view> KeysFor(model::Protocol protocol) {
  return protocol == model::Protocol::kMessages ? std::span<const std::string_view>(kBudgetKey)
                                                : std::span<const std::string_view>(kLevelKey);
}

inline const llm::ProtocolSpec& ProtocolSpecFor(model::Protocol protocol) {
  return llm::ProtocolSpecs()[static_cast<std::size_t>(protocol)];
}

inline std::vector<std::string> NoListingHeaders() { return {}; }

inline std::vector<std::string> Words(std::span<const std::string_view> source) {
  std::vector<std::string> out;
  out.reserve(source.size());
  for (const std::string_view word : source) out.emplace_back(word);
  return out;
}

inline std::vector<std::string> OllamaEfforts() { return Words(kOllamaEfforts); }
inline std::vector<std::string> NvidiaEfforts() { return Words(kNvidiaEfforts); }
inline std::vector<std::string> CloudEfforts() { return Words(kCloudEfforts); }

inline model::RouteSpec ListedRoute(model::Protocol protocol, std::string_view default_address,
                                    std::span<const std::string_view> keys = {},
                                    std::vector<std::string> (*effort_names)() = nullptr) {
  const llm::ProtocolSpec& shape = ProtocolSpecFor(protocol);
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

std::span<const model::Vendor> RegisteredRows();
std::span<const model::Vendor> OllamaRows();
std::span<const model::Vendor> OllamaCloudRows();
std::span<const model::Vendor> OpenAIRows();
std::span<const model::Vendor> DeepSeekRows();
std::span<const model::Vendor> NvidiaRows();
std::span<const model::Vendor> TencentRows();
std::span<const model::Vendor> LlamaCppRows();
std::span<const model::Vendor> AnthropicRows();

}  // namespace pu::vendors
