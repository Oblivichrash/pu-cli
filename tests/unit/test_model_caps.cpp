// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "pu/products/model_listing.hpp"

namespace {

namespace products = pu::products;

products::ModelEntry ModelWith(const std::string& id, const products::Capabilities& caps) {
  products::ModelEntry entry;
  entry.id = id;
  entry.caps = caps;
  return entry;
}

}  // namespace

TEST_CASE("A capabilities row says what the model accepts and where it must be told", "[caps]") {
  products::Capabilities caps;
  caps.supports_tools = true;
  caps.supports_images = true;
  caps.reasoning = products::ReasoningSupport{
      {products::ReasoningEffort::kOff, products::ReasoningEffort::kMinimal,
       products::ReasoningEffort::kLow, products::ReasoningEffort::kMedium,
       products::ReasoningEffort::kHigh, products::ReasoningEffort::kXHigh,
       products::ReasoningEffort::kMax},
      std::nullopt,
      true,
      true,
  };
  caps.max_input_tokens = 200000;
  caps.credits = "x0.17 credits";

  const std::vector<products::ModelEntry> models = {ModelWith("deepseek-v4-pro", caps)};
  const std::string rendered =
      products::FormatModelList(models, "workbuddy", "https://x.invalid/v2", "deepseek-v4-pro",
                           products::ListingDetail::kCaps);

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
  const std::vector<products::ModelEntry> models = {ModelWith("plain", {})};
  const std::string rendered = products::FormatModelList(models, "ollama", "http://127.0.0.1:1",
                                                    "plain", products::ListingDetail::kCaps);

  REQUIRE(rendered.find("plain") != std::string::npos);
  REQUIRE(rendered.find("tools") == std::string::npos);
  REQUIRE(rendered.find("only-reasoning") == std::string::npos);
  REQUIRE(rendered.find("effort=") == std::string::npos);
  REQUIRE(rendered.find("max-in=") == std::string::npos);
}

TEST_CASE("The id list is unchanged by the capability renderer", "[caps]") {
  products::Capabilities caps;
  caps.supports_tools = true;
  caps.credits = "x0.06 credits";
  const std::vector<products::ModelEntry> models = {ModelWith("cheap", caps)};

  const std::string ids =
      products::FormatModelList(models, "workbuddy", "https://x.invalid/v2", "cheap");
  const std::string with_caps = products::FormatModelList(models, "workbuddy", "https://x.invalid/v2",
                                                     "cheap", products::ListingDetail::kCaps);

  REQUIRE(ids.find("cheap") != std::string::npos);
  REQUIRE(ids.find("x0.06 credits") != std::string::npos);
  REQUIRE(ids.find("tools") == std::string::npos);
  REQUIRE(with_caps.find("tools") != std::string::npos);
  REQUIRE(with_caps.find("x0.06 credits") != std::string::npos);
}

TEST_CASE("The active marker is the same column in both renderings", "[caps]") {
  products::Capabilities caps;
  caps.supports_tools = true;
  const std::vector<products::ModelEntry> models = {ModelWith("a", {}), ModelWith("the-active", caps)};

  const std::string with_caps = products::FormatModelList(models, "openai", "https://x.invalid/v1",
                                                     "the-active", products::ListingDetail::kCaps);
  REQUIRE(with_caps.find("the-active (active)") != std::string::npos);
  REQUIRE(with_caps.find("a (active)") == std::string::npos);
}
