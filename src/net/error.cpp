// SPDX-License-Identifier: GPL-3.0-only

#include "pu/net/error.hpp"

#include <string>

namespace pu::net {

namespace {

struct category_impl final : std::error_category {
  const char* name() const noexcept override { return "pu.net"; }

  std::string message(int v) const override {
    switch (static_cast<errc>(v)) {
      case errc::unreachable:
        return "the provider could not be reached";
      case errc::timed_out:
        return "the provider did not answer in time";
      case errc::tls_failed:
        return "the TLS handshake or certificate failed";
      case errc::refused:
        return "the provider refused the request";
      case errc::bad_response:
        return "the provider answered something this protocol has no shape for";
      case errc::invalid_request:
        return "the request is not one this client will send";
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

}  // namespace pu::net
