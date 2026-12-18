// SPDX-License-Identifier: GPL-3.0-only
#include "products/workbuddy/reasoning.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>

namespace pu::products {
namespace {

constexpr std::array<std::string_view, 7> kEffortRanks = {
    "off", "minimal", "low", "medium", "high", "xhigh", "max",
};

std::optional<int> EffortRank(std::string_view effort) {
  const auto found = std::find(kEffortRanks.begin(), kEffortRanks.end(), effort);
  if (found == kEffortRanks.end()) return std::nullopt;
  return static_cast<int>(found - kEffortRanks.begin());
}

bool IsDisabledThinking(const boost::json::value& value) {
  const boost::json::object* object = value.if_object();
  return object != nullptr && object->contains("type") &&
         object->at("type").is_string() &&
         boost::json::value_to<std::string>(object->at("type")) == "disabled";
}

bool HasDisabledThinking(const boost::json::object& body) {
  if (const auto thinking = body.find("thinking");
      thinking != body.end() && IsDisabledThinking(thinking->value())) {
    return true;
  }
  const auto extra = body.find("extra_body");
  if (extra == body.end()) return false;
  const boost::json::object* extra_object = extra->value().if_object();
  if (extra_object == nullptr) return false;
  const auto thinking = extra_object->find("thinking");
  return thinking != extra_object->end() && IsDisabledThinking(thinking->value());
}

}  // namespace

std::string NormalizeWorkBuddyEffort(std::string_view requested,
                                   std::span<const std::string> supported) {
  const std::optional<int> requested_rank = EffortRank(requested);
  if (!requested_rank.has_value() || supported.empty()) return std::string(requested);

  std::optional<int> nearest;
  for (const std::string& effort : supported) {
    const std::optional<int> rank = EffortRank(effort);
    if (!rank.has_value()) continue;
    if (!nearest.has_value() ||
        std::abs(*rank - *requested_rank) < std::abs(*nearest - *requested_rank)) {
      nearest = rank;
    }
  }
  if (!nearest.has_value()) return std::string(requested);

  return std::string(kEffortRanks[static_cast<std::size_t>(*nearest)]);
}

void NormalizeWorkBuddyReasoning(boost::json::value& body,
                                std::span<const std::string> supported) {
  boost::json::object* object = body.if_object();
  if (object == nullptr) return;

  if (HasDisabledThinking(*object)) {
    object->erase("reasoning_effort");
    object->erase("reasoningEffort");
    return;
  }

  const auto effort = object->find("reasoning_effort");
  if (effort == object->end() || !effort->value().is_string()) return;
  effort->value() = NormalizeWorkBuddyEffort(
      boost::json::value_to<std::string>(effort->value()), supported);
}

}  // namespace pu::products
