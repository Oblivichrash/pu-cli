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
    }
    return "an unknown failure";
  }

  // The code's own identity. A code compares equal to its enumerator and to nothing else,
  // so `code == llm::errc::rate_limited` holds without any cross-category table.
  std::error_condition default_error_condition(int v) const noexcept override {
    return {v, *this};
  }
};

const category_impl kCategory;

}  // namespace

const std::error_category& category() noexcept { return kCategory; }

std::error_code make_error_code(errc e) noexcept {
  return {static_cast<int>(e), kCategory};
}

}  // namespace pu::llm
