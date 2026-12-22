// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/llm/request_style.hpp"
#include "pu/llm/error.hpp"
#include "pu/llm/model_listing.hpp"
#include "pu/products/profile.hpp"
#include "pu/products/reasoning.hpp"

namespace pu::llm {

class RouteAdapter {
 public:
  virtual ~RouteAdapter() = default;

  virtual std::unique_ptr<ModelLister> MakeListing() const = 0;
  virtual std::vector<std::string> ListingHeaders() const { return {}; }
  virtual RequestStyle MakeRequestStyle(std::string_view conversation_id) const {
    (void)conversation_id;
    return {};
  }

  virtual std::vector<products::ReasoningEffort> FallbackEfforts() const { return {}; }
  virtual products::NativeReasoning ResolveReasoning(
      const products::ReasoningOptions& requested,
      const products::ModelProfile& profile) const = 0;

  virtual void AdaptWireRequest(boost::json::value& body) const { (void)body; }
  virtual errc ClassifyError(std::string_view native_code) const {
    (void)native_code;
    return errc{};
  }
};

struct ProviderContext {
  std::shared_ptr<RouteAdapter> route;
  products::NativeReasoning reasoning;
};

}  // namespace pu::llm
