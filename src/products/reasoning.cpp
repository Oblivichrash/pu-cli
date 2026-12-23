// SPDX-License-Identifier: GPL-3.0-only
#include "pu/products/reasoning.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace pu::products {
namespace {

constexpr std::array<ReasoningEffort, 8> kEfforts = {
    ReasoningEffort::kOff,    ReasoningEffort::kMinimal, ReasoningEffort::kLow,
    ReasoningEffort::kMedium, ReasoningEffort::kHigh,    ReasoningEffort::kXHigh,
    ReasoningEffort::kMax,    ReasoningEffort::kUltra,
};

bool ConvertsBetweenMaximumLevels(ReasoningEffort requested, ReasoningEffort candidate) {
  return (requested == ReasoningEffort::kMax && candidate == ReasoningEffort::kUltra) ||
         (requested == ReasoningEffort::kUltra && candidate == ReasoningEffort::kMax);
}

ReasoningEffort NearestSupported(ReasoningEffort requested,
                                  const std::vector<ReasoningEffort>& supported) {
  ReasoningEffort nearest = requested;
  int nearest_distance = std::numeric_limits<int>::max();
  for (ReasoningEffort candidate : supported) {
    if (ConvertsBetweenMaximumLevels(requested, candidate)) continue;
    const int distance = std::abs(ReasoningEffortRank(requested) - ReasoningEffortRank(candidate));
    if (distance >= nearest_distance) continue;
    nearest = candidate;
    nearest_distance = distance;
  }
  return nearest;
}

}  // namespace

std::string_view ReasoningEffortName(ReasoningEffort effort) {
  switch (effort) {
    case ReasoningEffort::kOff:
      return "off";
    case ReasoningEffort::kMinimal:
      return "minimal";
    case ReasoningEffort::kLow:
      return "low";
    case ReasoningEffort::kMedium:
      return "medium";
    case ReasoningEffort::kHigh:
      return "high";
    case ReasoningEffort::kXHigh:
      return "xhigh";
    case ReasoningEffort::kMax:
      return "max";
    case ReasoningEffort::kUltra:
      return "ultra";
  }
  return "";
}

std::optional<ReasoningEffort> ParseReasoningEffort(std::string_view name) {
  for (ReasoningEffort effort : kEfforts) {
    if (ReasoningEffortName(effort) == name) return effort;
  }
  return std::nullopt;
}

int ReasoningEffortRank(ReasoningEffort effort) {
  for (std::size_t i = 0; i < kEfforts.size(); ++i) {
    if (kEfforts[i] == effort) return static_cast<int>(i);
  }
  return -1;
}

std::vector<ReasoningEffort> ReasoningEfforts() {
  return {kEfforts.begin(), kEfforts.end()};
}

ReasoningDialect NoneEffortDialect(bool include_ultra) {
  ReasoningDialect dialect;
  dialect.control = ReasoningControl::kEffort;
  dialect.labels = {
      {ReasoningEffort::kOff, "none"},
      {ReasoningEffort::kMinimal, "minimal"},
      {ReasoningEffort::kLow, "low"},
      {ReasoningEffort::kMedium, "medium"},
      {ReasoningEffort::kHigh, "high"},
      {ReasoningEffort::kXHigh, "xhigh"},
      {ReasoningEffort::kMax, "max"},
  };
  if (include_ultra) dialect.labels.push_back({ReasoningEffort::kUltra, "ultra"});
  return dialect;
}

std::optional<ReasoningEffort> CanonicalEffort(const ReasoningDialect& dialect,
                                                 std::string_view native_word) {
  for (const auto& [effort, word] : dialect.labels) {
    if (word == native_word) return effort;
  }
  return std::nullopt;
}

std::string NativeEffort(const ReasoningDialect& dialect, ReasoningEffort effort) {
  for (const auto& [candidate, word] : dialect.labels) {
    if (candidate == effort) return word;
  }
  return {};
}

NativeReasoning ResolveReasoning(const ReasoningDialect& dialect,
                                  const ReasoningOptions& requested,
                                  const std::optional<ReasoningSupport>& support) {
  if (dialect.control == ReasoningControl::kNone) {
    if (requested.effort || requested.budget_tokens) {
      throw std::invalid_argument("this route does not carry a reasoning control");
    }
    return {};
  }

  if (dialect.control == ReasoningControl::kBudget) {
    if (requested.effort) {
      throw std::invalid_argument("this route carries a reasoning budget, not a reasoning level");
    }
    if (!requested.budget_tokens) return {};
    if (*requested.budget_tokens <= 0) {
      throw std::invalid_argument("the reasoning budget must be a positive number of tokens");
    }
    NativeReasoning resolved;
    resolved.kind = NativeReasoning::Kind::kBudget;
    resolved.budget_tokens = *requested.budget_tokens;
    return resolved;
  }

  if (requested.budget_tokens) {
    throw std::invalid_argument("this route carries a reasoning level, not a reasoning budget");
  }
  if (!requested.effort) {
    if (support && support->requires_level) {
      throw std::invalid_argument("this model is answered only with a reasoning level");
    }
    return {};
  }

  ReasoningEffort effort = *requested.effort;
  const bool exact_only = effort == ReasoningEffort::kMax ||
                          effort == ReasoningEffort::kUltra;
  if (effort == ReasoningEffort::kOff && support && !support->can_disable) {
    throw std::invalid_argument("this model does not allow reasoning to be turned off");
  }
  if (effort != ReasoningEffort::kOff && support && !support->levels.empty()) {
    const bool exact = std::find(support->levels.begin(), support->levels.end(), effort) !=
                       support->levels.end();
    if (!exact && exact_only) {
      throw std::invalid_argument("this model does not carry the reasoning effort '" +
                                  std::string(ReasoningEffortName(effort)) + "'");
    }
    if (!exact) effort = NearestSupported(effort, support->levels);
  }

  std::string native = NativeEffort(dialect, effort);
  if (native.empty()) {
    throw std::invalid_argument("this route does not carry the reasoning level '" +
                                std::string(ReasoningEffortName(effort)) + "'");
  }

  NativeReasoning resolved;
  resolved.kind = NativeReasoning::Kind::kEffort;
  resolved.effort = effort;
  resolved.native_word = std::move(native);
  return resolved;
}

}  // namespace pu::products
