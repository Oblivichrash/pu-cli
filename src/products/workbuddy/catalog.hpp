// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <string>
#include <vector>

#include <boost/json.hpp>

#include "pu/products/model_listing.hpp"

namespace pu::products {

std::string WorkBuddyCatalogUrl(const std::string& address);
std::unique_ptr<ModelLister> MakeWorkBuddyLister(std::vector<std::string> headers);

}  // namespace pu::products
