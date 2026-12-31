// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/provider_error.hpp"

#include <string>

namespace pu::core {

namespace {

struct provider_category_impl final : std::error_category {
  // Still `pu.llm`: the vocabulary moved to `core` because both `llm` and
  // `products` raise it, but the outcomes it names are the provider's, and
  // tooling that already reads `pu.llm` keeps working.
  const char* name() const noexcept override { return "pu.llm"; }

  std::string message(int v) const override {
    switch (static_cast<provider_errc>(v)) {
      case provider_errc::provider_refused:
        return "the provider refused the request";
      case provider_errc::provider_unavailable:
        return "the provider could not be reached or is not serving";
      case provider_errc::rate_limited:
        return "the provider is rate limiting";
      case provider_errc::bad_response:
        return "the provider answered something this protocol has no shape for";
      case provider_errc::not_supported:
        return "the product, or this build of its protocol, cannot carry what the turn asks";
      case provider_errc::incomplete_tool_call:
        return "a tool call was cut off before its arguments were complete";
      case provider_errc::request_too_large:
        return "the model or the upstream refused the context as too long";
      case provider_errc::upstream_busy:
        return "the upstream is busy and asks the request to be repeated later";
    }
    return "an unknown failure";
  }
};

const provider_category_impl kProviderCategory;

}  // namespace

const std::error_category& provider_category() noexcept { return kProviderCategory; }

std::error_code make_provider_error_code(provider_errc e) noexcept {
  return {static_cast<int>(e), kProviderCategory};
}

}  // namespace pu::core
