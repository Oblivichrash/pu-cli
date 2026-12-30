// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace pu {

struct SecurityPolicy {
  std::optional<std::string> sandbox_root;
  std::optional<std::size_t> max_command_length;
  std::vector<std::string> forbidden_patterns;
  std::vector<std::string> approval_patterns;
};

}  // namespace pu
