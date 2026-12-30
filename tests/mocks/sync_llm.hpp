// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>

#include "pu/llm/llm_provider.hpp"

namespace pu::tests {

// Test doubles that answer without I/O derive from this adapter; production providers
// implement ChatAsync directly.
class SyncLLM : public LLMProvider {
 public:
  boost::asio::awaitable<ChatResult> ChatAsync(
      const ChatRequest& request, boost::asio::io_context&,
      CancellationToken) override {
    co_return Chat(request);
  }
};

}  // namespace pu::tests
