// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <exception>
#include <system_error>

namespace pu {

// Reduces a code from another category to this project's own.
//
// error_code == error_condition asks the category of the *code*, so a std::system_error
// carrying an asio or filesystem code can never answer a pu::condition: the comparison is
// answered by a category that does not know it, and returns false without a word. That is why
// this is not optional where a failure is raised or read, and why a foreign `ec` is never
// passed to a throw as it is.
std::error_code classify(const std::error_code& external) noexcept;

// The code behind an exception, whatever it was thrown as. A boundary that catches
// std::exception has no other way to learn what the failure was, and guessing from the type or
// reading the message are the two habits this module exists to end.
std::error_code FailsWith(const std::exception& e) noexcept;

}  // namespace pu
