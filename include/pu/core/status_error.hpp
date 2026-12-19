// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include <string>

namespace pu::http {

// What the peer said when it answered with a status this client refuses to pass on. The
// error_code stays the identity the boundaries switch on; the fields are the facts only the
// wire held -- the number it answered, where it was asked, its own words, and how long it
// asked to be left alone. A reader that needs none of that catches std::system_error and
// reads the code, as everywhere else in this build.
class StatusError final : public std::system_error {
 public:
  StatusError(std::error_code code, unsigned status, std::string summary, std::string url = {},
              std::string body = {}, std::string retry_after = {}, std::string business_code = {})
      : std::system_error(code, What(status, summary)),
        status_(status),
        url_(std::move(url)),
        body_(std::move(body)),
        retry_after_(std::move(retry_after)),
        business_code_(std::move(business_code)) {}

  unsigned status() const noexcept { return status_; }
  const std::string& url() const noexcept { return url_; }
  const std::string& body() const noexcept { return body_; }
  const std::string& retry_after() const noexcept { return retry_after_; }
  const std::string& business_code() const noexcept { return business_code_; }

 private:
  // The words a reader sees: the number first, the peer's summary beside it, and the code's
  // own message() after both, as every std::system_error reads.
  static std::string What(unsigned status, const std::string& summary) {
    std::string text = "HTTP error " + std::to_string(status);
    if (!summary.empty()) text += ": " + summary;
    return text;
  }

  unsigned status_;
  std::string url_;
  std::string body_;
  std::string retry_after_;
  std::string business_code_;
};

}  // namespace pu::http
