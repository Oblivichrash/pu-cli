// SPDX-License-Identifier: GPL-3.0-only
#include "pu/error/classify.hpp"

#include "pu/error/errc.hpp"
#include "pu/llm/error.hpp"
#include "pu/net/error.hpp"

#include <exception>
#include <system_error>

namespace pu {

std::error_code classify(const std::error_code& external) noexcept {
  // Already ours: a second pass through the generic codes would lose it.
  if (&external.category() == &category()) return external;

  // The standard is the common currency. Asio, the filesystem and Boost.JSON each publish
  // what their codes mean through default_error_condition(), so reading that is what lets this
  // file name no library at all -- a dependency added later needs no line here.
  //
  // A category that answers with its own condition rather than a std::errc -- Boost.Beast's
  // timeout is one, and so are asio.netdb and asio.misc -- is not translated here. Reading a
  // foreign condition as if it were a std::errc would be a guess, so the code says so and the
  // call site that knows the context maps it by hand. See `beast::error::timeout` in
  // beast_http_client.cpp.
  const std::error_condition generic = external.default_error_condition();
  if (&generic.category() != &std::generic_category()) return net::errc::unreachable;

  switch (static_cast<std::errc>(generic.value())) {
    case std::errc::timed_out:
      return net::errc::timed_out;
    case std::errc::connection_refused:
    case std::errc::connection_reset:
    case std::errc::connection_aborted:
    case std::errc::host_unreachable:
    case std::errc::network_unreachable:
    case std::errc::broken_pipe:
    case std::errc::not_connected:
      return net::errc::unreachable;
    case std::errc::operation_canceled:
      return errc::cancelled;
    case std::errc::no_such_file_or_directory:
    case std::errc::permission_denied:
    case std::errc::read_only_file_system:
    case std::errc::file_exists:
    case std::errc::no_space_on_device:
      return errc::io_failure;
    case std::errc::function_not_supported:
      return errc::not_supported;
    case std::errc::invalid_argument:
      return errc::invalid_request;
    case std::errc::illegal_byte_sequence:
      return errc::invalid_json;
    case std::errc::protocol_error:
      return llm::errc::bad_response;
    case std::errc::resource_unavailable_try_again:
      return llm::errc::rate_limited;
    default:
      break;
  }
  // An unrecognised failure is the other end's problem. Reporting it as the caller's mistake is
  // the worse reading, because it tells someone to fix a command that was fine.
  return net::errc::unreachable;
}

std::error_code FailsWith(const std::exception& e) noexcept {
  if (const auto* system = dynamic_cast<const std::system_error*>(&e)) return system->code();
  // Something that is not a system_error carries no code, so it is read as the one thing every
  // such failure has in common: it happened here, and the caller's input did not cause it.
  return errc::invalid_request;
}

}  // namespace pu
