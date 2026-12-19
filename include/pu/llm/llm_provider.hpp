// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <boost/asio.hpp>

#include "pu/llm/llm_types.hpp"

namespace pu {

class LLMProvider {
 public:
  virtual ~LLMProvider() = default;

  virtual ChatResult Chat(const ChatRequest& request) = 0;

  // Coroutine entry point for concurrent provider calls. The default
  // implementation runs the synchronous Chat on the current coroutine
  // executor; subclasses may override with true async I/O.
  virtual boost::asio::awaitable<ChatResult> ChatAsync(
      const ChatRequest& request, boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None()) {
    (void)ioc;
    (void)cancel_token;
    co_return Chat(request);
  }
};

}  // namespace pu
