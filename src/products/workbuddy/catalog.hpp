// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/http_client.hpp"
#include "pu/products/model_listing.hpp"

#include <string>
#include <vector>

namespace pu::products {

inline std::string WorkBuddyCatalogUrl(const std::string& address) {
  constexpr std::string_view kVersionSegment = "/v2";
  std::string origin = address;
  if (origin.ends_with(kVersionSegment)) {
    origin.resize(origin.size() - kVersionSegment.size());
  }
  return origin + "/v3/config";
}

class WorkBuddyModelLister final : public products::ModelLister {
 public:
  explicit WorkBuddyModelLister(std::vector<std::string> headers = {});

  std::vector<products::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                            http::HttpClient& http) const override;

  std::optional<products::ListingTarget> Target(const std::string& address) const override;

 private:
  std::vector<std::string> headers_;
};

}  // namespace pu::products
