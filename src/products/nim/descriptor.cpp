// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include <array>
#include <string_view>

namespace pu::products {
namespace {

// What hosted NIM's own 501 says when a route offers a handle it does not
// support. The rule is the product's; nothing outside src/products reads it.
bool NimRefusesContinuation(const http::StatusError& failure) {
  if (failure.status() != 501) return false;
  const auto says = [](std::string_view text) {
    return text.find("previous_response_id") != std::string_view::npos &&
           text.find("not supported") != std::string_view::npos;
  };
  return says(failure.body()) || says(failure.what());
}

class NimRouteAdapter final : public StandardRouteAdapter {
 public:
  using StandardRouteAdapter::StandardRouteAdapter;

  bool RefusesContinuation(const http::StatusError& failure) const override {
    return NimRefusesContinuation(failure);
  }
};

// The Anthropic messages protocol carries no effort vocabulary. Until NIM
// publishes a thinking contract for /v1/messages, leave reasoning unconfigured.
std::shared_ptr<products::RouteAdapter> MakeNimMessagesRoute() {
  return std::make_shared<NimRouteAdapter>(&MakeNimLister,
                                           products::ReasoningDialect{});
}

const std::array<products::RouteSpec, 3> kRoutes = {{
    ListedRoute(products::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
                &MakeNimRoute, products::ReasoningControl::kEffort,
                products::KeyRequirement::kRequired),
    {
        .protocol = products::Protocol::kResponses,
        .default_address = "https://integrate.api.nvidia.com/v1",
        .make_adapter = &MakeNimRoute,
        .transcription_path = {},
        .key_requirement = products::KeyRequirement::kRequired,
        .reasoning_control = products::ReasoningControl::kEffort,
        .server_state = false,
        .auth = std::nullopt,
    },
    {
        .protocol = products::Protocol::kMessages,
        .default_address = "https://integrate.api.nvidia.com/v1",
        .make_adapter = &MakeNimMessagesRoute,
        .transcription_path = {},
        .key_requirement = products::KeyRequirement::kRequired,
        .reasoning_control = products::ReasoningControl::kNone,
        .server_state = std::nullopt,
        .auth = std::nullopt,
    },
}};

}  // namespace

std::shared_ptr<products::RouteAdapter> MakeNimRoute() {
  return std::make_shared<NimRouteAdapter>(&MakeNimLister,
                                           products::NoneEffortDialect(false));
}

std::span<const products::Product> NimRows() {
  static const products::Product product = [] {
    products::Product p = MakeProduct(
        products::ProductId::kNim, "nim", "NVIDIA_API_KEY", kRoutes);
    p.billing = {products::BillingKind::kReported, "cost", "usd"};
    return p;
  }();
  return {&product, 1};
}

}  // namespace pu::products
