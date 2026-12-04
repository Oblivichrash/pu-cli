// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "pu/llm/model_listing.hpp"

using namespace pu;

TEST_CASE("[tencent] the catalogue is read on the chat base's origin, not under it",
          "[tencent]") {
  REQUIRE(llm::TencentCatalogUrl("https://copilot.tencent.com/v2") ==
          "https://copilot.tencent.com/v3/config");
}

TEST_CASE("[tencent] a base carrying no version segment keeps its path",
          "[tencent]") {
  REQUIRE(llm::TencentCatalogUrl("https://copilot.example.com") ==
          "https://copilot.example.com/v3/config");
}

TEST_CASE("[tencent] only the trailing v2 segment is replaced", "[tencent]") {
  REQUIRE(llm::TencentCatalogUrl("https://proxy.example.com/copilot/v2") ==
          "https://proxy.example.com/copilot/v3/config");
}
