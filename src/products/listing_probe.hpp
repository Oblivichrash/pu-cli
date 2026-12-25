// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "pu/products/model_binding.hpp"

namespace pu::products {

struct ListingReport {
  std::string product;
  std::string url;
  unsigned http_status = 0;
  size_t bytes = 0;
  size_t entries = 0;
  bool parsed = false;

  std::map<std::string, std::set<std::string>> keys;

  std::vector<std::string> shape_fields_absent;

  std::string error;

  bool Succeeded() const { return parsed; }
};

ListingReport ProbeListing(const ModelBinding& endpoint, pu::http::HttpClient& http);

std::string FormatListingReport(const ListingReport& report);

}  // namespace pu::products
