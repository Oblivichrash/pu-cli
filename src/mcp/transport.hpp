// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace pu::mcp {

// The protocol version this build speaks: declared in the initialize body and carried on
// every request that follows it.
inline constexpr std::string_view kMcpProtocolVersion = "2025-06-18";

using MessageCallback = std::function<void(const std::string&)>;

class Transport {
 public:
  virtual ~Transport() = default;
  virtual bool Start(MessageCallback on_message) = 0;
  virtual void Stop() = 0;
  virtual bool WriteLine(const std::string& line) = 0;
};

}  // namespace pu::mcp
