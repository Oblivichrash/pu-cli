// SPDX-License-Identifier: GPL-3.0-only

#include "pu/session/error.hpp"

#include <string>

namespace pu::session {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.session"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::invalid_request:
        return "the value is not one this session can serve";
      case errc::no_such_turn:
        return "the session never had that turn";
    }
    return "an unknown failure";
  }

  // The code's own identity. A code compares equal to its enumerator and to nothing else,
  // so `code == session::errc::invalid_request` holds without any cross-category table.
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

}  // namespace pu::session
