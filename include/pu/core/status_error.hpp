// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <system_error>

#include <string>

namespace pu::http {

// HTTP status failure carrying the raw facts the wire supplied.
class StatusError final : public std::system_error {
 public:
  StatusError(std::error_code code, unsigned status, std::string summary, std::string url = {},
              std::string body = {}, std::string retry_after = {})
      : std::system_error(code, What(status, summary)),
        status_(status),
        url_(std::move(url)),
        body_(std::move(body)),
        retry_after_(std::move(retry_after)) {}

  unsigned status() const noexcept { return status_; }
  const std::string& url() const noexcept { return url_; }
  const std::string& body() const noexcept { return body_; }
  const std::string& retry_after() const noexcept { return retry_after_; }

 private:
  // what() = "HTTP error <status>[: <summary>]: <code.message()>"
  static std::string What(unsigned status, const std::string& summary) {
    std::string text = "HTTP error " + std::to_string(status);
    if (!summary.empty()) text += ": " + summary;
    return text;
  }

  unsigned status_;
  std::string url_;
  std::string body_;
  std::string retry_after_;
};

}  // namespace pu::http
