// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

#include <chrono>
#include <optional>
#include <string>

namespace pu::llm {

struct UpstreamFailure {
  std::string code;
  std::string message;
  std::optional<std::chrono::milliseconds> retry_after;
};

UpstreamFailure ParseUpstreamFailure(const std::string& body);
bool RepeatableBusinessCode(std::string_view code);
bool RefusalBusinessCode(std::string_view code);
bool ContextOverflowCode(std::string_view code);

}  // namespace pu::llm
