// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/cost.hpp"
#include "pu/core/content.hpp"
#include "pu/core/provider_error.hpp"
#include "pu/core/request_style.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/products/profile.hpp"
#include "pu/products/reasoning.hpp"

namespace pu::products {

class RouteAdapter {
 public:
  virtual ~RouteAdapter() = default;

  virtual std::unique_ptr<ModelLister> MakeListing() const = 0;
  virtual std::vector<std::string> ListingHeaders() const { return {}; }
  virtual core::RequestStyle MakeRequestStyle(std::string_view conversation_id) const {
    (void)conversation_id;
    return {};
  }

  virtual std::vector<ReasoningEffort> FallbackEfforts() const { return {}; }
  virtual NativeReasoning ResolveReasoning(
      const ReasoningOptions& requested,
      const ModelProfile& profile) const = 0;

  virtual void AdaptWireRequest(boost::json::value& body) const { (void)body; }
  virtual core::provider_errc ClassifyError(std::string_view native_code) const {
    (void)native_code;
    return core::provider_errc{};
  }
  // Whether this product's own HTTP failure says the continuation handle was
  // refused. The rule belongs to the product; the generic layer only hands over
  // the error it caught and replays when the product says so.
  virtual bool RefusesContinuation(const std::system_error& failure) const {
    (void)failure;
    return false;
  }
  // Product-specific pricing. Returns nullopt when this route does not price turns.
  virtual std::optional<pu::Cost> CalculateCost(const pu::TokenUsage& usage) const {
    (void)usage;
    return std::nullopt;
  }
};

struct ProviderContext {
  std::shared_ptr<RouteAdapter> route;
  NativeReasoning reasoning;
};

}  // namespace pu::products
