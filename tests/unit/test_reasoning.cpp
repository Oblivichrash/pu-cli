// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <stdexcept>
#include <vector>

#include "pu/products/reasoning.hpp"

using namespace pu::products;

namespace {

ReasoningDialect Dialect() {
  return NoneEffortDialect(true);
}

ReasoningSupport Support(std::vector<ReasoningEffort> levels,
                         bool can_disable = false) {
  ReasoningSupport support;
  support.levels = std::move(levels);
  support.can_disable = can_disable;
  return support;
}

NativeReasoning Resolve(ReasoningEffort requested,
                        std::optional<ReasoningSupport> support = std::nullopt) {
  ReasoningOptions options;
  options.effort = requested;
  return ResolveReasoning(Dialect(), options, support);
}

}  // namespace

TEST_CASE("The canonical effort vocabulary keeps max and ultra distinct", "[reasoning]") {
  REQUIRE(ReasoningEffortName(ReasoningEffort::kMax) == "max");
  REQUIRE(ReasoningEffortName(ReasoningEffort::kUltra) == "ultra");
  REQUIRE(ParseReasoningEffort("max") == ReasoningEffort::kMax);
  REQUIRE(ParseReasoningEffort("ultra") == ReasoningEffort::kUltra);
  REQUIRE_FALSE(ParseReasoningEffort("none").has_value());
}

TEST_CASE("Max and ultra are never converted into another level", "[reasoning]") {
  const auto support = Support({ReasoningEffort::kOff, ReasoningEffort::kLow,
                                ReasoningEffort::kMedium, ReasoningEffort::kHigh,
                                ReasoningEffort::kXHigh, ReasoningEffort::kMax},
                               true);
  REQUIRE(Resolve(ReasoningEffort::kMax, support).native_word == "max");
  REQUIRE_THROWS_AS(Resolve(ReasoningEffort::kUltra, support), std::invalid_argument);
}

TEST_CASE("Off is exact and means disable rather than a low level", "[reasoning]") {
  REQUIRE_THROWS_AS(
      Resolve(ReasoningEffort::kOff,
              Support({ReasoningEffort::kLow, ReasoningEffort::kMedium})),
      std::invalid_argument);
  REQUIRE(Resolve(ReasoningEffort::kOff,
                  Support({ReasoningEffort::kHigh}, true))
              .native_word == "none");
}

TEST_CASE("An ordinary level resolves to the nearest supported level", "[reasoning]") {
  const auto support = Support({ReasoningEffort::kLow, ReasoningEffort::kHigh});
  REQUIRE(Resolve(ReasoningEffort::kMedium, support).native_word == "low");
  REQUIRE(Resolve(ReasoningEffort::kXHigh, support).native_word == "high");
}

TEST_CASE("A budget route keeps budgets separate from efforts", "[reasoning]") {
  ReasoningDialect dialect;
  dialect.control = ReasoningControl::kBudget;
  ReasoningOptions options;
  options.budget_tokens = 4096;
  const NativeReasoning resolved = ResolveReasoning(dialect, options, std::nullopt);
  REQUIRE(resolved.kind == NativeReasoning::Kind::kBudget);
  REQUIRE(resolved.budget_tokens == 4096);

  options.budget_tokens.reset();
  options.effort = ReasoningEffort::kHigh;
  REQUIRE_THROWS_AS(ResolveReasoning(dialect, options, std::nullopt), std::invalid_argument);
}
