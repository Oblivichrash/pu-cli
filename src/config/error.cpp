// SPDX-License-Identifier: GPL-3.0-only

#include "pu/config/error.hpp"

#include <string>

namespace pu::config {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.config"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::invalid_config:
        return "the configuration is wrong";
      case errc::not_found:
        return "the configuration the caller pointed at does not exist";
      case errc::invalid_request:
        return "the value does not serve";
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

}  // namespace pu::config
