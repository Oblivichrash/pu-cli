// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdexcept>
#include <string>

namespace pu {

class RuntimeError : public std::runtime_error {
 public:
  explicit RuntimeError(const std::string& msg) : std::runtime_error(msg) {}
};

class RequestRefused : public RuntimeError {
 public:
  using RuntimeError::RuntimeError;
};

class NotFound : public RuntimeError {
 public:
  using RuntimeError::RuntimeError;
};

class GenericError : public RuntimeError {
 public:
  using RuntimeError::RuntimeError;
};

class HttpError : public GenericError {
 public:
  explicit HttpError(const std::string& msg, unsigned status = 0)
      : GenericError(msg), status_(status) {}

  unsigned status() const { return status_; }

  bool IsTransient() const {
    if (transient_) return true;
    return status_ == 429 || status_ == 408 || status_ >= 500;
  }

  void MarkTransient() { transient_ = true; }

 private:
  unsigned status_ = 0;
  bool transient_ = false;
};

}  // namespace pu
