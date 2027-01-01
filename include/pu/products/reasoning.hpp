// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pu::products {

enum class ReasoningEffort {
  kOff,
  kMinimal,
  kLow,
  kMedium,
  kHigh,
  kXHigh,
  kMax,
  kUltra,
};

enum class ReasoningControl {
  kNone,
  kEffort,
  kBudget,
};

// Whether a route replays reasoning on a tool-carrying request, and what a
// tool call turn that thought nothing spells. See docs/providers.md.
struct ReasoningEchoSpec {
  bool echoes_with_tools = false;
  std::optional<std::string_view> tool_call_fallback{};

  bool Echoes(bool carries_tools) const { return echoes_with_tools && carries_tools; }
};

// DeepSeek and WorkBuddy refuse a tool call turn that names no reasoning.
inline constexpr ReasoningEchoSpec kEchoToolCallsWithEmptyFallback{true, ""};

// A product that reads the field back and refuses no turn that has none.
inline constexpr ReasoningEchoSpec kEchoToolCalls{true, std::nullopt};

struct ReasoningOptions {
  std::optional<ReasoningEffort> effort;
  std::optional<int> budget_tokens;
};

struct ReasoningSupport {
  std::vector<ReasoningEffort> levels;
  std::optional<ReasoningEffort> default_level;
  bool can_disable = false;
  bool requires_level = false;
};

struct ReasoningDialect {
  ReasoningControl control = ReasoningControl::kNone;
  std::vector<std::pair<ReasoningEffort, std::string>> labels;
};

struct NativeReasoning {
  enum class Kind {
    kOmit,
    kEffort,
    kBudget,
  };

  Kind kind = Kind::kOmit;
  ReasoningEffort effort = ReasoningEffort::kOff;
  std::string native_word;
  int budget_tokens = 0;
};

std::string_view ReasoningEffortName(ReasoningEffort effort);
std::optional<ReasoningEffort> ParseReasoningEffort(std::string_view name);
int ReasoningEffortRank(ReasoningEffort effort);
std::vector<ReasoningEffort> ReasoningEfforts();
ReasoningDialect NoneEffortDialect(bool include_ultra);

std::optional<ReasoningEffort> CanonicalEffort(const ReasoningDialect& dialect,
                                                 std::string_view native_word);
std::string NativeEffort(const ReasoningDialect& dialect, ReasoningEffort effort);
NativeReasoning ResolveReasoning(const ReasoningDialect& dialect,
                                  const ReasoningOptions& requested,
                                  const std::optional<ReasoningSupport>& support);

}  // namespace pu::products
