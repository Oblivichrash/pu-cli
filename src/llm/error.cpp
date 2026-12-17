// SPDX-License-Identifier: GPL-3.0-only

#include "pu/llm/error.hpp"

#include <string>

namespace pu::llm {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.llm"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::provider_refused:
        return "the provider refused the request";
      case errc::provider_unavailable:
        return "the provider could not be reached or is not serving";
      case errc::rate_limited:
        return "the provider is rate limiting";
      case errc::bad_response:
        return "the provider answered something this protocol has no shape for";
      case errc::not_supported:
        return "the product, or this build of its protocol, cannot carry what the turn asks";
      case errc::incomplete_tool_call:
        return "a tool call was cut off before its arguments were complete";
      case errc::request_too_large:
        return "the model or the upstream refused the context as too long";
      case errc::upstream_busy:
        return "the upstream is busy and asks the request to be repeated later";
    }
    return "an unknown failure";
  }

};

const category_impl kCategory;

}  // namespace

const std::error_category& category() noexcept { return kCategory; }

std::error_code make_error_code(errc e) noexcept {
  return {static_cast<int>(e), kCategory};
}

}  // namespace pu::llm
