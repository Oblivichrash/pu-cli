// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include "pu/llm/llm_types.hpp"

namespace pu {

class LLMProvider {
 public:
  virtual ~LLMProvider() = default;

  virtual ChatResult Chat(const ChatRequest& request) = 0;
};

}  // namespace pu
