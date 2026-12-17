// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/json.hpp>

namespace pu::vendors {

void NormalizeTencentRequest(boost::json::value& request);

}  // namespace pu::vendors
