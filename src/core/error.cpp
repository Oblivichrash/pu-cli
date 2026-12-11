// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/error.hpp"

#include <string>

namespace pu::core {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.core"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::cancelled:
        return "the operation was cancelled";
      case errc::interrupted:
        return "a signal interrupted the operation";
      case errc::invalid_url:
        return "the URL is malformed";
      case errc::sandbox_refused:
        return "the sandbox refused the call";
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

}  // namespace pu::core
