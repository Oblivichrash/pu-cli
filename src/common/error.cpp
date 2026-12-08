// SPDX-License-Identifier: GPL-3.0-only

#include "pu/common/error.hpp"

#include <string>

namespace pu::common {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.common"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::cancelled:
        return "the request was cancelled";
      case errc::interrupted:
        return "a signal or a person stopped it";
      case errc::sandbox_refused:
        return "the sandbox refused the call";
    }
    return "an unknown failure";
  }

  // The code's own identity. A code compares equal to its enumerator and to nothing else,
  // so `code == common::errc::cancelled` holds without any cross-category table.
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

}  // namespace pu::common
