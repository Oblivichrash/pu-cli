// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/error.hpp"
#include <system_error>
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>



namespace pu::http {

class Url {
 public:
  static Url Parse(std::string_view text) {
    const std::size_t scheme_end = text.find("://");
    if (scheme_end == std::string_view::npos) throw std::system_error{core::errc::invalid_url, "Invalid URL: " + std::string(text)};

    Url url;
    url.scheme_ = Lower(text.substr(0, scheme_end));
    if (url.scheme_ != "http" && url.scheme_ != "https") {
      throw std::system_error{core::errc::invalid_url, "Invalid URL scheme: " + url.scheme_};
    }

    const std::size_t authority_begin = scheme_end + 3;
    const std::size_t authority_end = text.find_first_of("/?#", authority_begin);
    const std::string_view authority = text.substr(
        authority_begin,
        authority_end == std::string_view::npos ? std::string_view::npos
                                                : authority_end - authority_begin);
    if (authority.empty()) throw std::system_error{core::errc::invalid_url, "Invalid URL: " + std::string(text)};

    if (authority.front() == '[') {
      const std::size_t close = authority.find(']');
      if (close == std::string_view::npos) throw std::system_error{core::errc::invalid_url, "Invalid URL: " + std::string(text)};
      url.host_ = std::string(authority.substr(0, close + 1));
      if (close + 1 < authority.size()) {
        if (authority[close + 1] != ':') throw std::system_error{core::errc::invalid_url, "Invalid URL: " + std::string(text)};
        url.port_ = std::string(authority.substr(close + 2));
      }
    } else {
      const std::size_t colon = authority.find(':');
      url.host_ = std::string(authority.substr(0, colon));
      if (colon != std::string_view::npos) url.port_ = std::string(authority.substr(colon + 1));
    }
    if (url.host_.empty()) throw std::system_error{core::errc::invalid_url, "Invalid URL: " + std::string(text)};
    if (!url.port_.empty() && !Digits(url.port_)) throw std::system_error{core::errc::invalid_url, "Invalid URL port: " + url.port_};
    if (url.port_.empty()) url.port_ = url.scheme_ == "https" ? "443" : "80";

    url.target_ = authority_end == std::string_view::npos
                      ? std::string("/")
                      : std::string(text.substr(authority_end));
    if (url.target_.empty()) url.target_ = "/";
    url.text_ = std::string(text);
    return url;
  }

  std::string_view scheme() const { return scheme_; }
  std::string_view address() const { return host_; }
  std::string_view port() const { return port_; }
  std::string_view target() const { return target_; }
  std::string_view str() const { return text_; }

  bool is_http() const { return scheme_ == "http"; }
  bool is_https() const { return scheme_ == "https"; }

  bool is_loopback() const {
    std::string name = Lower(host_);
    if (name.size() >= 2 && name.front() == '[' && name.back() == ']') {
      name = name.substr(1, name.size() - 2);
    }
    return name == "localhost" || name == "127.0.0.1" || name == "::1" ||
           name.ends_with(".localhost");
  }

 private:
  static std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    return out;
  }

  static bool Digits(std::string_view text) {
    if (text.empty()) return false;
    return std::all_of(text.begin(), text.end(),
                       [](unsigned char c) { return std::isdigit(c) != 0; });
  }

  std::string scheme_;
  std::string host_;
  std::string port_;
  std::string target_;
  std::string text_;
};

}  // namespace pu::http
