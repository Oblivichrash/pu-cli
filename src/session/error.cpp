// SPDX-License-Identifier: GPL-3.0-only

#include "pu/session/error.hpp"

#include <string>

namespace pu::session {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.session"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::invalid_value:
        return "the value is not one this session can serve";
      case errc::state_conflict:
        return "the session is busy: a tool call is still pending";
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

}  // namespace pu::session
