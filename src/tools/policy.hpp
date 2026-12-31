// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "pu/core/tool_types.hpp"

namespace pu::tools {

enum class Risk { kSafe, kNeutral, kApproval, kDangerous };

struct Assessment {
  Risk risk = Risk::kSafe;
  std::string reason;  // why, when the reason is what the model needs to hear
};

Assessment Assess(std::string_view command, const SecurityPolicy* policy);

bool MatchesAnyPattern(std::string_view command, const std::vector<std::string>& patterns);

}  // namespace pu::tools
