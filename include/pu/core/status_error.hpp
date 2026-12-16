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

// The status a failure carried, or 0 when it came from somewhere no status exists -- a
// socket that would not open, a parse that would not go. A reader that wants the number
// asks here instead of parsing the words it sits in.
inline unsigned StatusOf(const std::system_error& e) noexcept {
  const auto* carried = dynamic_cast<const StatusError*>(&e);
  return carried ? carried->status() : 0;
}

// The Retry-After the peer named, or an empty string when it named none.
inline const std::string& RetryAfterOf(const std::system_error& e) noexcept {
  static const std::string kNone;
  const auto* carried = dynamic_cast<const StatusError*>(&e);
  return carried ? carried->retry_after() : kNone;
}

inline const std::string& BusinessCodeOf(const std::system_error& e) noexcept {
  static const std::string kNone;
  const auto* carried = dynamic_cast<const StatusError*>(&e);
  return carried ? carried->business_code() : kNone;
}

inline const std::string& BodyOf(const std::system_error& e) noexcept {
  static const std::string kNone;
  const auto* carried = dynamic_cast<const StatusError*>(&e);
  return carried ? carried->body() : kNone;
}

}  // namespace pu::http
