// SPDX-License-Identifier: GPL-3.0-only
#include "products/support.hpp"

#include "products/catalogue.hpp"

#include <array>
#include <memory>
#include <string_view>

namespace pu::products {
namespace {

// NIM's 501 means a route refuses a continuation handle it does not support.
bool NimRefusesContinuation(const std::system_error& failure) {
  if (failure.code().value() != 501) return false;
  const auto says = [](std::string_view text) {
    return text.find("previous_response_id") != std::string_view::npos &&
           text.find("not supported") != std::string_view::npos;
  };
  return says(failure.what());
}

class NimRouteAdapter final : public StandardRouteAdapter {
 public:
  using StandardRouteAdapter::StandardRouteAdapter;

  bool RefusesContinuation(const std::system_error& failure) const override {
    return NimRefusesContinuation(failure);
  }
};

}  // namespace

std::shared_ptr<products::RouteAdapter> MakeNimRoute() {
  return std::make_shared<NimRouteAdapter>(&MakeNimLister,
                                           products::NoneEffortDialect(false));
}

// NIM /v1/messages uses AnthropicAuth (x-api-key + anthropic-version), not Bearer,
// and carries no thinking contract (ReasoningControl::kNone).
std::shared_ptr<products::RouteAdapter> MakeNimMessagesRoute() {
  return std::make_shared<StandardRouteAdapter>(&MakeNimMessagesLister,
                                                products::ReasoningDialect{});
}

std::unique_ptr<products::ModelLister> MakeNimMessagesLister(
    products::ReasoningDialect dialect) {
  return std::make_unique<ShapeModelLister>(
      ShapeModelLister::Options{
          .shape = products::CompatibleCatalogShape(),
          .dialect = std::move(dialect),
          .url = [](const std::string& address) { return address + "/v1/models"; },
          .headers = {},
          .auth = core::AnthropicAuth(),
          .parser = {},
      });
}

namespace {

const std::array<products::RouteSpec, 3> kRoutes = {{
    EchoingRoute(products::Protocol::kChatCompletions, "https://integrate.api.nvidia.com/v1",
                 &MakeNimRoute, products::ReasoningControl::kEffort,
                 products::kEchoToolCalls, products::KeyRequirement::kRequired),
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
