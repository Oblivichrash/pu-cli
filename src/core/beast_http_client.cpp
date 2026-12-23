// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/beast_http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/status_error.hpp"
#include "pu/core/text.hpp"
#include "core/url.hpp"
#include "pu/core/upstream_failure.hpp"
#include "pu/core/http_error.hpp"
#include "pu/core/error.hpp"
#include <system_error>


#include <boost/asio.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/version.hpp>
#include <boost/json.hpp>

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <memory>
#include <regex>
#include <thread>

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <wincrypt.h>
#endif

namespace pu::http {

namespace beast = boost::beast;
namespace net = boost::asio;
using tcp = net::ip::tcp;

#ifdef _WIN32
namespace {

void AddWindowsRootStore(net::ssl::context& ctx) {
  HCERTSTORE store = CertOpenSystemStoreA(0, "ROOT");
  if (store == nullptr) {
    spdlog::warn("Could not open the Windows root store; HTTPS verification may fail");
    return;
  }

  X509_STORE* x509_store = SSL_CTX_get_cert_store(ctx.native_handle());
  std::size_t added = 0;
  for (PCCERT_CONTEXT cert = nullptr;
       (cert = CertEnumCertificatesInStore(store, cert)) != nullptr;) {
    const unsigned char* der = cert->pbCertEncoded;
    X509* parsed = d2i_X509(nullptr, &der, static_cast<long>(cert->cbCertEncoded));
    if (parsed == nullptr) {
      ERR_clear_error();
      continue;
    }
    if (X509_STORE_add_cert(x509_store, parsed) == 1) {
      ++added;
    } else {
      ERR_clear_error();
    }
    X509_free(parsed);
  }
  CertCloseStore(store, 0);

  if (added == 0) spdlog::warn("No certificates loaded from the Windows root store");
}

}  // namespace
#endif

template <typename SslStream>
void ConfigureSslStream(SslStream& stream, std::string_view address) {
  const std::string name(address);
  beast::error_code address_error;
  net::ip::make_address(name, address_error);
  if (address_error) {
    if (::SSL_set_tlsext_host_name(stream.native_handle(), name.c_str()) != 1) {
      throw std::system_error{core::errc::tls_failed, "cannot set the TLS server name"};
    }
  }
  stream.set_verify_callback(net::ssl::host_name_verification(name));
}

BeastHttpClient::BeastHttpClient(HttpBudgets budgets)
    : ssl_ctx_(net::ssl::context::tlsv12_client), budgets_(budgets) {
  ssl_ctx_.set_default_verify_paths();
#ifdef _WIN32
  AddWindowsRootStore(ssl_ctx_);
#endif
  ssl_ctx_.set_verify_mode(net::ssl::verify_peer);
}

void BeastHttpClient::SetInterruptChecker(std::function<bool()> checker) {
  interrupt_checker_ = std::move(checker);
}

void BeastHttpClient::AddTrustedCertificate(const std::string& pem) {
  BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
  if (bio == nullptr) throw std::system_error{core::errc::tls_failed, "cannot read the TLS certificate"};
  X509* cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
  BIO_free(bio);
  if (cert == nullptr) throw std::system_error{core::errc::tls_failed, "cannot parse the TLS certificate"};
  const int added = X509_STORE_add_cert(SSL_CTX_get_cert_store(ssl_ctx_.native_handle()), cert);
  X509_free(cert);
  if (added != 1) throw std::system_error{core::errc::tls_failed, "cannot trust the TLS certificate"};
}

void BeastHttpClient::CheckCancel(CancellationToken token) const {
  if (token.IsCancelled()) {
    throw std::system_error{core::errc::cancelled, "request cancelled"};
  }
  if (interrupt_checker_ && interrupt_checker_()) {
    throw std::system_error{core::errc::interrupted, "a signal interrupted the request"};
  }
}


namespace {

template <typename Request>
void AddHeaders(Request& req, const std::vector<std::string>& headers) {
  for (const auto& h : headers) {
    size_t pos = h.find(':');
    if (pos != std::string::npos) {
      req.set(text::Trim(std::string_view(h).substr(0, pos)),
              text::Trim(std::string_view(h).substr(pos + 1)));
    }
  }
}

template <typename Request>
void ApplyHeaders(Request& req, const std::string& address, const std::string& body,
                  const std::vector<std::string>& headers) {
  req.set(beast::http::field::host, address);
  req.set(beast::http::field::content_type, "application/json");
  req.set(beast::http::field::content_length, std::to_string(body.size()));
  AddHeaders(req, headers);
  req.body() = body;
}

// The header a peer named beside a refusal, or nothing.
template <typename Response>
std::string HeaderOf(const Response& res, beast::http::field name) {
  const auto it = res.find(name);
  return it == res.end() ? std::string{} : std::string(it->value());
}

std::string BudgetText(std::chrono::milliseconds budget) {
  const long long ms = budget.count();
  return ms % 1000 == 0 ? std::to_string(ms / 1000) + "s" : std::to_string(ms) + "ms";
}

// A deadline is this client's own fact: it set the budget and named the operation, so an
// expired deadline is thrown here as core::errc::timed_out. Every other wire failure keeps
// the code Beast/asio raised.
std::system_error HttpFailure(const beast::error_code& ec, std::string_view operation,
                              std::chrono::milliseconds budget) {
  return ec == beast::error::timeout
             ? std::system_error{
                   core::errc::timed_out,
                   std::string("HTTP ") + std::string(operation) + " timed out after " + BudgetText(budget)}
             : std::system_error{std::error_code(ec),
                                 std::string("HTTP ") + std::string(operation) + " failed: " + ec.message()};
}


template <typename Start>
beast::error_code Drive(net::io_context& ioc, Start start) {
  beast::error_code reported;
  ioc.restart();
  start([&reported](beast::error_code ec, auto&&...) { reported = ec; });
  ioc.run();
  return reported;
}

template <typename Stream>
void ConnectWithDeadline(net::io_context& ioc, Stream& stream,
                         const tcp::resolver::results_type& endpoints, HttpBudgets budgets) {
  stream.expires_after(budgets.connect);
  const beast::error_code ec =
      Drive(ioc, [&](auto handler) { stream.async_connect(endpoints, handler); });
  if (ec) throw HttpFailure(ec, "connect", budgets.connect);
}

template <typename SslStream>
void HandshakeWithDeadline(net::io_context& ioc, SslStream& stream, HttpBudgets budgets) {
  beast::get_lowest_layer(stream).expires_after(budgets.connect);
  const beast::error_code ec = Drive(ioc, [&](auto handler) {
    stream.async_handshake(net::ssl::stream_base::client, handler);
  });
  if (ec) throw HttpFailure(ec, "TLS handshake", budgets.connect);
}

template <typename Stream, typename Request>
void WriteWithDeadline(net::io_context& ioc, Stream& stream, const Request& req,
                       std::chrono::milliseconds budget) {
  beast::get_lowest_layer(stream).expires_after(budget);
  const beast::error_code ec =
      Drive(ioc, [&](auto handler) { beast::http::async_write(stream, req, handler); });
  if (ec) throw HttpFailure(ec, "request write", budget);
}

template <typename Stream>
beast::http::response<beast::http::string_body> ReadWithDeadline(net::io_context& ioc,
                                                                Stream& stream,
                                                                beast::flat_buffer& buffer,
                                                                HttpBudgets budgets) {
  beast::http::response<beast::http::string_body> res;
  beast::get_lowest_layer(stream).expires_after(budgets.read_idle);
  const beast::error_code ec = Drive(ioc, [&](auto handler) {
    beast::http::async_read(stream, buffer, res, handler);
  });
  if (ec) throw HttpFailure(ec, "response read", budgets.read_idle);
  return res;
}

}  // namespace

namespace {

void LogErrorCause(const boost::json::value& j) {
  const std::string cause = json::ErrorMessage(j);
  const std::string request_id = json::ValueOrDefault<std::string>(j, "requestId", "");
  const std::string code = [&j] {
    const auto c = json::OptionalOrDefault<int>(j, "code");
    return c ? std::to_string(*c) : std::string{};
  }();

  if (cause.empty() && code.empty() && request_id.empty()) return;

  std::string detail;
  if (!code.empty()) detail += " code=" + code;
  if (!request_id.empty()) detail += " requestId=" + request_id;
  spdlog::warn("product rejected the request:{}{}", detail,
               cause.empty() ? "" : " cause=" + cause);
}

std::string SummarizeErrorBody(const std::string& body) {
  if (body.empty()) return "";

  const std::string text = platform::FromPipedOutput(body);
  std::string message;
  try {
    const boost::json::value parsed = boost::json::parse(text);
    message = json::UserFacingError(parsed);
    LogErrorCause(parsed);
  } catch (const boost::system::system_error&) {
  }
  if (message.empty()) message = text;

  const std::string one_line = text::CollapseWhitespace(message);

  constexpr std::size_t kMaxDetail = 400;
  if (one_line.size() <= kMaxDetail) return one_line;
  return one_line.substr(0, kMaxDetail) + "...";
}

// A status a provider answered with. The status itself is not the identity of the failure --
// what a caller does about it is -- so it is read into an error once, here. The number, the
// address, the peer's own words and the Retry-After travel on the error as fields, because
// they exist only at this door and a reader that needs one should not parse the words back.
[[noreturn]] inline void ThrowStatus(unsigned status, const std::string& url,
                                     const std::string& body, const std::string& retry_after) {
  const std::error_code kind = std::error_code(static_cast<http::errc>(status));
  if (!body.empty()) spdlog::debug("HTTP {} error body: {}", status, body);
  throw StatusError(kind, status, SummarizeErrorBody(body), url, body, retry_after,
                    llm::ParseUpstreamFailure(body).code);
}

}  // namespace

http::Response BeastHttpClient::Get(const std::string& url,
                                    const std::vector<std::string>& headers) {
  const auto parts = http::Url::Parse(url);
  if (parts.is_http() && !parts.is_loopback()) {
    throw std::system_error{core::errc::invalid_request, "refusing a plaintext http request to " + std::string(parts.address())};
  }

  net::io_context ioc;
  tcp::resolver resolver(ioc);
  beast::tcp_stream stream(ioc);
  const auto endpoints = resolver.resolve(std::string(parts.address()), std::string(parts.port()));
  ConnectWithDeadline(ioc, stream, endpoints, budgets_);

  beast::http::request<beast::http::string_body> req(beast::http::verb::get, std::string(parts.target()), 11);
  req.set(beast::http::field::host, std::string(parts.address()));
  AddHeaders(req, headers);

  beast::http::response<beast::http::string_body> res;
  beast::flat_buffer buffer;

  if (parts.is_https()) {
    beast::ssl_stream<beast::tcp_stream> ssl_stream(std::move(stream), ssl_ctx_);
    ConfigureSslStream(ssl_stream, parts.address());
    HandshakeWithDeadline(ioc, ssl_stream, budgets_);
    WriteWithDeadline(ioc, ssl_stream, req, budgets_.write_idle);
    res = ReadWithDeadline(ioc, ssl_stream, buffer, budgets_);
    beast::error_code ec;
    beast::get_lowest_layer(ssl_stream).socket().shutdown(tcp::socket::shutdown_both, ec);
  } else {
    WriteWithDeadline(ioc, stream, req, budgets_.write_idle);
    res = ReadWithDeadline(ioc, stream, buffer, budgets_);
    beast::error_code ec;
    stream.socket().shutdown(tcp::socket::shutdown_both, ec);
  }

  const unsigned status = res.result_int();
  if (status >= 400) ThrowStatus(status, url, res.body(), HeaderOf(res, beast::http::field::retry_after));

  return Response{status, std::move(res.body())};
}

boost::asio::awaitable<Response> BeastHttpClient::GetAsync(
    const std::string& url,
    const std::vector<std::string>& headers,
    boost::asio::io_context& ioc,
    CancellationToken cancel_token) {
  CheckCancel(cancel_token);
  const auto parts = http::Url::Parse(url);
  if (parts.is_http() && !parts.is_loopback()) {
    throw std::system_error{core::errc::invalid_request,
                            "refusing a plaintext http request to " + std::string(parts.address())};
  }

  tcp::resolver resolver(ioc);
  auto endpoints = co_await resolver.async_resolve(
      std::string(parts.address()), std::string(parts.port()), boost::asio::use_awaitable);
  CheckCancel(cancel_token);

  if (parts.is_https()) {
    beast::tcp_stream stream(ioc);
    stream.expires_after(budgets_.connect);
    beast::error_code connect_ec;
    co_await beast::get_lowest_layer(stream).async_connect(
        endpoints, net::redirect_error(net::use_awaitable, connect_ec));
    if (connect_ec) throw HttpFailure(connect_ec, "connect", budgets_.connect);
    CheckCancel(cancel_token);

    beast::ssl_stream<beast::tcp_stream> ssl_stream(std::move(stream), ssl_ctx_);
    ConfigureSslStream(ssl_stream, parts.address());
    beast::get_lowest_layer(ssl_stream).expires_after(budgets_.connect);
    beast::error_code handshake_ec;
    co_await ssl_stream.async_handshake(
        net::ssl::stream_base::client, net::redirect_error(net::use_awaitable, handshake_ec));
    if (handshake_ec) throw HttpFailure(handshake_ec, "TLS handshake", budgets_.connect);
    CheckCancel(cancel_token);

    beast::http::request<beast::http::string_body> req(
        beast::http::verb::get, std::string(parts.target()), 11);
    AddHeaders(req, headers);
    req.set(beast::http::field::host, std::string(parts.address()));

    beast::get_lowest_layer(ssl_stream).expires_after(budgets_.write_idle);
    beast::error_code write_ec;
    co_await beast::http::async_write(
        ssl_stream, req, net::redirect_error(net::use_awaitable, write_ec));
    if (write_ec) throw HttpFailure(write_ec, "request write", budgets_.write_idle);
    CheckCancel(cancel_token);

    beast::flat_buffer buffer;
    beast::http::response<beast::http::string_body> res;
    beast::get_lowest_layer(ssl_stream).expires_after(budgets_.read_idle);
    beast::error_code read_ec;
    co_await beast::http::async_read(
        ssl_stream, buffer, res, net::redirect_error(net::use_awaitable, read_ec));
    if (read_ec) throw HttpFailure(read_ec, "response read", budgets_.read_idle);
    CheckCancel(cancel_token);

    const unsigned status = res.result_int();
    if (status >= 400) {
      ThrowStatus(status, url, res.body(), HeaderOf(res, beast::http::field::retry_after));
    }
    co_return Response{status, std::move(res.body())};
  }

  beast::tcp_stream stream(ioc);
  stream.expires_after(budgets_.connect);
  beast::error_code connect_ec;
  co_await beast::get_lowest_layer(stream).async_connect(
      endpoints, net::redirect_error(net::use_awaitable, connect_ec));
  if (connect_ec) throw HttpFailure(connect_ec, "connect", budgets_.connect);

  beast::http::request<beast::http::string_body> req(
      beast::http::verb::get, std::string(parts.target()), 11);
  AddHeaders(req, headers);
  req.set(beast::http::field::host, std::string(parts.address()));

  stream.expires_after(budgets_.write_idle);
  beast::error_code write_ec;
  co_await beast::http::async_write(
      stream, req, net::redirect_error(net::use_awaitable, write_ec));
  if (write_ec) throw HttpFailure(write_ec, "request write", budgets_.write_idle);
  CheckCancel(cancel_token);

  beast::flat_buffer buffer;
  beast::http::response<beast::http::string_body> res;
  stream.expires_after(budgets_.read_idle);
  beast::error_code read_ec;
  co_await beast::http::async_read(
      stream, buffer, res, net::redirect_error(net::use_awaitable, read_ec));
  if (read_ec) throw HttpFailure(read_ec, "response read", budgets_.read_idle);
  CheckCancel(cancel_token);

  const unsigned status = res.result_int();
  if (status >= 400) {
    ThrowStatus(status, url, res.body(), HeaderOf(res, beast::http::field::retry_after));
  }
  co_return Response{status, std::move(res.body())};
}


boost::asio::awaitable<unsigned> BeastHttpClient::StreamRequestAsync(
    HttpMethod method, const std::string& url, const std::string& body,
    const std::vector<std::string>& headers, std::function<size_t(char*, size_t)> write_cb,
    boost::asio::io_context& ioc, CancellationToken cancel_token,
    std::function<void(const std::string&, const std::string&)> header_cb) {
  CheckCancel(cancel_token);
  const beast::http::verb verb =
      method == HttpMethod::kGet ? beast::http::verb::get : beast::http::verb::post;
  const auto parts = http::Url::Parse(url);
  if (parts.is_http() && !parts.is_loopback()) {
    throw std::system_error{core::errc::invalid_request,
                            "refusing a plaintext http request to " + std::string(parts.address())};
  }
  const bool use_ssl = parts.is_https();

  tcp::resolver resolver(ioc);
  auto endpoints = co_await resolver.async_resolve(
      std::string(parts.address()), std::string(parts.port()), boost::asio::use_awaitable);
  CheckCancel(cancel_token);

  beast::tcp_stream stream(ioc);
  stream.expires_after(budgets_.connect);
  beast::error_code connect_ec;
  co_await beast::get_lowest_layer(stream).async_connect(
      endpoints, net::redirect_error(net::use_awaitable, connect_ec));
  if (connect_ec) throw HttpFailure(connect_ec, "connect", budgets_.connect);
  CheckCancel(cancel_token);

  std::unique_ptr<beast::ssl_stream<beast::tcp_stream>> ssl_stream;
  if (use_ssl) {
    ssl_stream = std::make_unique<beast::ssl_stream<beast::tcp_stream>>(std::move(stream), ssl_ctx_);
    ConfigureSslStream(*ssl_stream, parts.address());
    beast::get_lowest_layer(*ssl_stream).expires_after(budgets_.connect);
    beast::error_code handshake_ec;
    co_await ssl_stream->async_handshake(
        net::ssl::stream_base::client, net::redirect_error(net::use_awaitable, handshake_ec));
    if (handshake_ec) throw HttpFailure(handshake_ec, "TLS handshake", budgets_.connect);
    CheckCancel(cancel_token);
  }

  beast::http::request<beast::http::string_body> req(verb, std::string(parts.target()), 11);
  ApplyHeaders(req, std::string(parts.address()), body, headers);

  const auto write = [&](auto& active_stream) -> boost::asio::awaitable<void> {
    beast::get_lowest_layer(active_stream).expires_after(budgets_.write_idle);
    beast::error_code write_ec;
    co_await beast::http::async_write(
        active_stream, req, net::redirect_error(net::use_awaitable, write_ec));
    if (write_ec) throw HttpFailure(write_ec, "request write", budgets_.write_idle);
  };

  if (use_ssl) {
    co_await write(*ssl_stream);
  } else {
    co_await write(stream);
  }

  beast::flat_buffer buffer;
  beast::http::response_parser<beast::http::buffer_body> parser;
  parser.body_limit(64 * 1024 * 1024);

  const auto read_header = [&](auto& active_stream) -> boost::asio::awaitable<void> {
    beast::get_lowest_layer(active_stream).expires_after(budgets_.header_idle);
    beast::error_code header_ec;
    co_await beast::http::async_read_header(
        active_stream, buffer, parser, net::redirect_error(net::use_awaitable, header_ec));
    if (header_ec) throw HttpFailure(header_ec, "response header", budgets_.header_idle);
  };

  if (use_ssl) {
    co_await read_header(*ssl_stream);
  } else {
    co_await read_header(stream);
  }

  const unsigned status = parser.get().result_int();
  const bool is_error = status >= 400;
  if (header_cb) {
    for (const auto& field : parser.get()) {
      header_cb(std::string(field.name_string()), std::string(field.value()));
    }
  }

  std::string error_body;
  char piece[16 * 1024];
  constexpr std::size_t kMaxErrorBody = 64 * 1024;
  const auto retry_after = HeaderOf(parser.get(), beast::http::field::retry_after);

  // A cancel that arrives while the body is in flight is left for the caller: the turn keeps
  // what already arrived rather than losing it here.
  while (!parser.is_done()) {
    parser.get().body().data = piece;
    parser.get().body().size = sizeof(piece);

    const auto read_some = [&](auto& active_stream) -> boost::asio::awaitable<void> {
      beast::get_lowest_layer(active_stream).expires_after(budgets_.stream_idle);
      beast::error_code body_ec;
      co_await beast::http::async_read_some(
          active_stream, buffer, parser, net::redirect_error(net::use_awaitable, body_ec));
      if (body_ec == beast::http::error::need_buffer) body_ec = {};
      if (body_ec) throw HttpFailure(body_ec, "response body", budgets_.stream_idle);
    };

    if (use_ssl) {
      co_await read_some(*ssl_stream);
    } else {
      co_await read_some(stream);
    }

    const std::size_t produced = sizeof(piece) - parser.get().body().size;
    if (produced == 0) continue;

    if (is_error) {
      if (error_body.size() < kMaxErrorBody) {
        error_body.append(piece, std::min(produced, kMaxErrorBody - error_body.size()));
      }
      continue;
    }

    if (write_cb(piece, produced) == 0) {
      throw std::system_error{core::errc::cancelled, "the reader stopped the stream"};
    }
  }

  if (use_ssl) {
    beast::error_code ec;
    beast::get_lowest_layer(*ssl_stream).socket().shutdown(tcp::socket::shutdown_both, ec);
  } else {
    beast::error_code ec;
    stream.socket().shutdown(tcp::socket::shutdown_both, ec);
  }

  if (is_error) ThrowStatus(status, url, error_body, retry_after);
  co_return status;
}

}  // namespace pu::http
