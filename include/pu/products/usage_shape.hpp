// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string_view>
#include <vector>

namespace pu::products {

struct UsageFieldPath {
  std::string_view parent{};
  std::string_view field{};
};

struct UsageShape {
  std::string_view usage_field = "usage";
  std::string_view prompt_tokens_field = "prompt_tokens";
  std::string_view completion_tokens_field = "completion_tokens";
  std::string_view total_tokens_field = "total_tokens";
  std::string_view reasoning_tokens_parent = "completion_tokens_details";
  std::string_view reasoning_tokens_field = "reasoning_tokens";
  std::vector<UsageFieldPath> cached_token_fields{
      {"prompt_tokens_details", "cached_tokens"},
      {"", "prompt_cache_hit_tokens"},
      {"", "cached_tokens"},
  };
};

}  // namespace pu::products
