// SPDX-License-Identifier: GPL-3.0-only

#include "pu/serve/error.hpp"

#include <string>

namespace pu::serve {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.serve"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::invalid_body:
        return "the body is not the shape this route reads";
      case errc::unknown_protocol:
        return "the protocol is not one this build carries";
      case errc::unknown_vendor:
        return "the vendor is not one this build carries";
      case errc::no_such_turn:
        return "the session never had that turn";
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

}  // namespace pu::serve
