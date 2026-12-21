// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/asio.hpp>

#include "pu/llm/llm_types.hpp"

namespace pu {

class LLMProvider {
 public:
  virtual ~LLMProvider() = default;

  // ChatAsync is the turn path; Chat stays for synchronous probes such as `models`.
  virtual ChatResult Chat(const ChatRequest& request) = 0;

  virtual boost::asio::awaitable<ChatResult> ChatAsync(
      const ChatRequest& request, boost::asio::io_context& ioc,
      CancellationToken cancel_token = CancellationToken::None()) = 0;
};

}  // namespace pu
