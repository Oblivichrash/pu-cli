// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

namespace pu::products {

void NormalizeWorkBuddyRequest(boost::json::value& request);

}  // namespace pu::products
