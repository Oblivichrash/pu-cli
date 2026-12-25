// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/status_error.hpp"
#include "pu/core/tool_types.hpp"
#include "pu/llm/error.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/request_style.hpp"
#include "pu/products/model_listing.hpp"
#include "pu/products/profile.hpp"
#include "pu/products/reasoning.hpp"

namespace pu::products {

class RouteAdapter {
 public:
  virtual ~RouteAdapter() = default;

  virtual std::unique_ptr<ModelLister> MakeListing() const = 0;
  virtual std::vector<std::string> ListingHeaders() const { return {}; }
  virtual llm::RequestStyle MakeRequestStyle(std::string_view conversation_id) const {
    (void)conversation_id;
    return {};
  }

  virtual std::vector<ReasoningEffort> FallbackEfforts() const { return {}; }
  virtual NativeReasoning ResolveReasoning(
      const ReasoningOptions& requested,
      const ModelProfile& profile) const = 0;

  virtual void AdaptWireRequest(boost::json::value& body) const { (void)body; }
  virtual llm::errc ClassifyError(std::string_view native_code) const {
    (void)native_code;
    return llm::errc{};
  }
  // Whether this product's own HTTP failure says the continuation handle was
  // refused. The rule belongs to the product; the generic layer only hands over
  // the error it caught and replays when the product says so.
  virtual bool RefusesContinuation(const http::StatusError& failure) const {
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
