// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "pu/llm/model_listing.hpp"

namespace {

namespace llm = pu::llm;
namespace model = pu::model;

model::ModelEntry ModelWith(const std::string& id, const model::Capabilities& caps) {
  model::ModelEntry entry;
  entry.id = id;
  entry.caps = caps;
  return entry;
}

}  // namespace

TEST_CASE("A capabilities row says what the model accepts and where it must be told", "[caps]") {
  model::Capabilities caps;
  caps.supports_tools = true;
  caps.supports_images = true;
  caps.reasoning = model::ReasoningSupport{
      {model::ReasoningEffort::kOff, model::ReasoningEffort::kMinimal,
       model::ReasoningEffort::kLow, model::ReasoningEffort::kMedium,
       model::ReasoningEffort::kHigh, model::ReasoningEffort::kXHigh,
       model::ReasoningEffort::kMax},
      std::nullopt,
      true,
      true,
  };
  caps.max_input_tokens = 200000;
  caps.credits = "x0.17 credits";

  const std::vector<model::ModelEntry> models = {ModelWith("deepseek-v4-pro", caps)};
  const std::string rendered =
      llm::FormatModelList(models, "workbuddy", "https://x.invalid/v2", "deepseek-v4-pro",
                           llm::ListingDetail::kCaps);

  REQUIRE(rendered.find("tools") != std::string::npos);
  REQUIRE(rendered.find("images") != std::string::npos);
  REQUIRE(rendered.find("reasoning") != std::string::npos);
  REQUIRE(rendered.find("only-reasoning") != std::string::npos);
  REQUIRE(rendered.find("levels=off, minimal, low, medium, high, xhigh, max") !=
          std::string::npos);
  REQUIRE(rendered.find("max-in=200000") != std::string::npos);
  REQUIRE(rendered.find("x0.17 credits") != std::string::npos);
}

TEST_CASE("A column the product said nothing about is absent, not empty", "[caps]") {
  const std::vector<model::ModelEntry> models = {ModelWith("plain", {})};
  const std::string rendered = llm::FormatModelList(models, "ollama", "http://127.0.0.1:1",
                                                    "plain", llm::ListingDetail::kCaps);

  REQUIRE(rendered.find("plain") != std::string::npos);
  REQUIRE(rendered.find("tools") == std::string::npos);
  REQUIRE(rendered.find("only-reasoning") == std::string::npos);
  REQUIRE(rendered.find("effort=") == std::string::npos);
  REQUIRE(rendered.find("max-in=") == std::string::npos);
}

TEST_CASE("The id list is unchanged by the capability renderer", "[caps]") {
  model::Capabilities caps;
  caps.supports_tools = true;
  caps.credits = "x0.06 credits";
  const std::vector<model::ModelEntry> models = {ModelWith("cheap", caps)};

  const std::string ids =
      llm::FormatModelList(models, "workbuddy", "https://x.invalid/v2", "cheap");
  const std::string with_caps = llm::FormatModelList(models, "workbuddy", "https://x.invalid/v2",
                                                     "cheap", llm::ListingDetail::kCaps);

  REQUIRE(ids.find("cheap") != std::string::npos);
  REQUIRE(ids.find("x0.06 credits") != std::string::npos);
  REQUIRE(ids.find("tools") == std::string::npos);
  REQUIRE(with_caps.find("tools") != std::string::npos);
  REQUIRE(with_caps.find("x0.06 credits") != std::string::npos);
}

TEST_CASE("The active marker is the same column in both renderings", "[caps]") {
  model::Capabilities caps;
  caps.supports_tools = true;
  const std::vector<model::ModelEntry> models = {ModelWith("a", {}), ModelWith("the-active", caps)};

  const std::string with_caps = llm::FormatModelList(models, "openai", "https://x.invalid/v1",
                                                     "the-active", llm::ListingDetail::kCaps);
  REQUIRE(with_caps.find("the-active (active)") != std::string::npos);
  REQUIRE(with_caps.find("a (active)") == std::string::npos);
}
