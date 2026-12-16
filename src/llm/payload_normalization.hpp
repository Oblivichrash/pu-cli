// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

namespace pu::llm {

boost::json::value NormalizeChatPayload(boost::json::value request);

}  // namespace pu::llm
