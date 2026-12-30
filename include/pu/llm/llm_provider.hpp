// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>

#include <functional>
#include <string>

#include "pu/core/retry.hpp"
#include "pu/llm/llm_types.hpp"

namespace pu {

// Optional turn hooks a provider may implement. The default no-op versions let
// runtime and session configure a provider without knowing its concrete wire
// implementation.
class LLMProvider {
 public:
  virtual ~LLMProvider() = default;

  // ChatAsync is the turn path; Chat stays for synchronous probes such as `models`.
  virtual ChatResult Chat(const ChatRequest& request) = 0;

  virtual boost::asio::awaitable<ChatResult> ChatAsync(
      const ChatRequest& request, boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None()) = 0;

  virtual void SetPayloadLookup(std::function<std::string(const ContentBlock&)>) {}
  virtual void SetConversationId(std::string) {}
  virtual void SetRetryPolicy(core::RetryPolicy) {}
};

}  // namespace pu
