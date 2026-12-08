// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

namespace pu::http {

// What a URL a caller named can be wrong about. Header-only: the category sits here because
// the only thrower is Url::Parse, and a dependency added later still includes this header.
//
// The category answers default_error_condition() with the code's own identity, so a code
// compares equal to its enumerator and to nothing else; there is no mapping to std::errc.
enum class errc {
  invalid_url,
};

class category_impl final : public std::error_category {
 public:
  const char* name() const noexcept override { return "pu.http"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::invalid_url:
        return "the URL is malformed";
    }
    return "an unknown failure";
  }

  std::error_condition default_error_condition(int v) const noexcept override {
    return {v, *this};
  }
};

inline const category_impl& category() noexcept {
  static category_impl instance;
  return instance;
}

inline std::error_code make_error_code(errc e) noexcept {
  return {static_cast<int>(e), category()};
}

}  // namespace pu::http

namespace std {
template <>
struct is_error_code_enum<pu::http::errc> : true_type {};
}  // namespace std
