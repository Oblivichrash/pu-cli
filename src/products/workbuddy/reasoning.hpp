// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pu::products {

std::string NormalizeWorkBuddyEffort(std::string_view requested,
                                   std::span<const std::string> supported);

void NormalizeWorkBuddyReasoning(boost::json::value& body,
                                std::span<const std::string> supported);

}  // namespace pu::products
