// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/beast_http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/logging.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/status_error.hpp"
#include "pu/core/text.hpp"
#include "core/url.hpp"
#include "pu/core/upstream_failure.hpp"
#include "pu/core/http_error.hpp"
#include "pu/core/error.hpp"
#include <system_error>


#include <boost/asio/redirect_error.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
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

// A wire failure crosses as the library raised it: the code is the beast/asio one, carried
// in this build's exception type, and whoever classifies it reads the condition it answers
// to. Beast's timeout answers default_error_condition() with its own condition rather than
// a std::errc, so the budget -- a fact only this file holds -- is what makes the timeout
// call, and an expired deadline is this client's own detection: it names core::errc::timed_out.
[[noreturn]] inline void ThrowDeadline(const beast::error_code& ec, const char* what,
                                       std::chrono::milliseconds budget) {
  if (ec == beast::error::timeout) {
    throw std::system_error{core::errc::timed_out,
                            std::string("HTTP ") + what + " timed out after " + BudgetText(budget)};
  }
  throw std::system_error{std::error_code(ec),
                          std::string("HTTP ") + what + " failed: " + ec.message()};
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
  if (ec) ThrowDeadline(ec, "connect", budgets.connect);
}

template <typename SslStream>
void HandshakeWithDeadline(net::io_context& ioc, SslStream& stream, HttpBudgets budgets) {
  beast::get_lowest_layer(stream).expires_after(budgets.connect);
  const beast::error_code ec = Drive(ioc, [&](auto handler) {
    stream.async_handshake(net::ssl::stream_base::client, handler);
  });
  if (ec) ThrowDeadline(ec, "TLS handshake", budgets.connect);
}

template <typename Stream, typename Request>
void WriteWithDeadline(net::io_context& ioc, Stream& stream, const Request& req,
                       std::chrono::milliseconds budget) {
  beast::get_lowest_layer(stream).expires_after(budget);
  const beast::error_code ec =
      Drive(ioc, [&](auto handler) { beast::http::async_write(stream, req, handler); });
  if (ec) ThrowDeadline(ec, "request write", budget);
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
  if (ec) ThrowDeadline(ec, "response read", budgets.read_idle);
  return res;
}

template <typename Stream>
class BodyStream {
 public:
  BodyStream(net::io_context& ioc, Stream& stream, beast::flat_buffer& buffer,
             HttpBudgets budgets, WriteCallback& write_cb, std::string& error_body,
             [[maybe_unused]] CancellationToken cancel_token, ResponseHeaderCallback& header_cb)
      : ioc_(ioc),
        stream_(stream),
        budgets_(budgets),
        buffer_(buffer),
        write_cb_(write_cb),
        header_cb_(header_cb),
        error_body_(error_body),
        cancel_token_(cancel_token) {
    parser_.body_limit(64 * 1024 * 1024);
  }

  unsigned Read() {
    ioc_.restart();
    ReadHeader();
    ioc_.run();
    if (reported_) {
      ThrowDeadline(reported_, header_failed_ ? "response header" : "response body",
                   header_failed_ ? budgets_.header_idle : budgets_.stream_idle);
    }
    if (is_error_) error_body_ = std::move(collected_);
    return status_;
  }

 private:
  void Arm(std::chrono::milliseconds budget) {
    beast::get_lowest_layer(stream_).expires_after(budget);
  }

  void ReadHeader() {
    Arm(budgets_.header_idle);
    beast::http::async_read_header(
        stream_, buffer_, parser_, [this](beast::error_code ec, std::size_t) {
          if (ec) {
            reported_ = ec;
            header_failed_ = true;
            return;
          }
          status_ = parser_.get().result_int();
          is_error_ = status_ >= 400;
          if (is_error_) retry_after_ = HeaderOf(parser_.get(), beast::http::field::retry_after);
          if (header_cb_) {
            for (const auto& field : parser_.get()) {
              header_cb_(std::string(field.name_string()), std::string(field.value()));
            }
          }
          ReadPiece();
        });
  }

  void ReadPiece() {
    if (parser_.is_done()) return;

    parser_.get().body().data = piece_;
    parser_.get().body().size = sizeof(piece_);
    Arm(budgets_.stream_idle);
    beast::http::async_read_some(
        stream_, buffer_, parser_, [this](beast::error_code ec, std::size_t) {
          if (ec == beast::http::error::need_buffer) ec = {};
          if (ec) {
            reported_ = ec;
            return;
          }
          if (!OnPiece()) return;
          ReadPiece();
        });
  }

  bool OnPiece() {
    const std::size_t produced = sizeof(piece_) - parser_.get().body().size;
    if (produced == 0) return true;

    if (is_error_) {
      constexpr std::size_t kMaxErrorBody = 64 * 1024;
      if (collected_.size() < kMaxErrorBody) {
        collected_.append(piece_, std::min(produced, kMaxErrorBody - collected_.size()));
      }
      return true;
    }

    if (write_cb_(piece_, produced) == 0) {
      refused_ = true;
      return false;
    }
    return true;
  }

 public:
  bool Refused() const { return refused_; }
  const std::string& RetryAfter() const { return retry_after_; }

 private:
  net::io_context& ioc_;
  Stream& stream_;
  HttpBudgets budgets_;
  beast::flat_buffer& buffer_;
  WriteCallback& write_cb_;
  ResponseHeaderCallback& header_cb_;
  std::string& error_body_;
  std::string retry_after_;
  CancellationToken cancel_token_;
  beast::http::response_parser<beast::http::buffer_body> parser_;
  char piece_[16 * 1024];
  std::string collected_;
  beast::error_code reported_;
  unsigned status_ = 0;
  bool is_error_ = false;
  bool refused_ = false;
  bool header_failed_ = false;
};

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

unsigned BeastHttpClient::StreamRequest(HttpMethod method, const std::string& url,
                                     const std::string& body,
                                     const std::vector<std::string>& headers,
                                     WriteCallback write_cb, CancellationToken cancel_token,
                                     ResponseHeaderCallback header_cb) {
  const beast::http::verb verb =
      method == HttpMethod::kGet ? beast::http::verb::get : beast::http::verb::post;
  auto start = std::chrono::steady_clock::now();

  try {
    CheckCancel(cancel_token);

    const auto parts = http::Url::Parse(url);
  if (parts.is_http() && !parts.is_loopback()) {
    throw std::system_error{core::errc::invalid_request, "refusing a plaintext http request to " + std::string(parts.address())};
  }
    const bool use_ssl = parts.is_https();

    net::io_context ioc;
    tcp::resolver resolver(ioc);
    beast::tcp_stream stream(ioc);

    auto endpoints = resolver.resolve(std::string(parts.address()), std::string(parts.port()));
    CheckCancel(cancel_token);
    ConnectWithDeadline(ioc, stream, endpoints, budgets_);
    CheckCancel(cancel_token);

    unsigned status = 0;
    std::string error_body;
    std::string retry_after;

    if (use_ssl) {
      beast::ssl_stream<beast::tcp_stream> ssl_stream(std::move(stream), ssl_ctx_);
      ConfigureSslStream(ssl_stream, parts.address());
      HandshakeWithDeadline(ioc, ssl_stream, budgets_);
      CheckCancel(cancel_token);

      beast::http::request<beast::http::string_body> req(verb, std::string(parts.target()), 11);
      ApplyHeaders(req, std::string(parts.address()), body, headers);
      WriteWithDeadline(ioc, ssl_stream, req, budgets_.write_idle);
      CheckCancel(cancel_token);

      beast::flat_buffer buffer;
      BodyStream<decltype(ssl_stream)> reader(ioc, ssl_stream, buffer, budgets_, write_cb,
                                              error_body, cancel_token, header_cb);
      status = reader.Read();
      retry_after = reader.RetryAfter();
      if (reader.Refused()) throw std::system_error{core::errc::cancelled, "the reader stopped the stream"};

      auto end = std::chrono::steady_clock::now();
      auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      SetLogDurationMs(duration_ms);
      spdlog::trace("HTTP {} {} {}ms", url, status, duration_ms);
      ClearLogDurationMs();

      beast::error_code ec;
      beast::get_lowest_layer(ssl_stream).socket().shutdown(tcp::socket::shutdown_both, ec);
    } else {
      beast::http::request<beast::http::string_body> req(verb, std::string(parts.target()), 11);
      ApplyHeaders(req, std::string(parts.address()), body, headers);
      WriteWithDeadline(ioc, stream, req, budgets_.write_idle);
      CheckCancel(cancel_token);

      beast::flat_buffer buffer;
      BodyStream<beast::tcp_stream> reader(ioc, stream, buffer, budgets_, write_cb, error_body,
                                           cancel_token, header_cb);
      status = reader.Read();
      retry_after = reader.RetryAfter();
      if (reader.Refused()) throw std::system_error{core::errc::cancelled, "the reader stopped the stream"};

      auto end = std::chrono::steady_clock::now();
      auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
      SetLogDurationMs(duration_ms);
      spdlog::trace("HTTP {} {} {}ms", url, status, duration_ms);
      ClearLogDurationMs();

      beast::error_code ec;
      stream.socket().shutdown(tcp::socket::shutdown_both, ec);
    }

    if (status >= 400) ThrowStatus(status, url, error_body, retry_after);
    return status;

  } catch (const std::exception& e) {
    auto end = std::chrono::steady_clock::now();
    auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
    SetLogDurationMs(duration_ms);
    spdlog::trace("HTTP {} error: {} {}ms", url, e.what(), duration_ms);
    ClearLogDurationMs();
    throw;
  }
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
    if (connect_ec) ThrowDeadline(connect_ec, "connect", budgets_.connect);
    CheckCancel(cancel_token);

    beast::ssl_stream<beast::tcp_stream> ssl_stream(std::move(stream), ssl_ctx_);
    ConfigureSslStream(ssl_stream, parts.address());
    beast::get_lowest_layer(ssl_stream).expires_after(budgets_.connect);
    beast::error_code handshake_ec;
    co_await ssl_stream.async_handshake(
        net::ssl::stream_base::client, net::redirect_error(net::use_awaitable, handshake_ec));
    if (handshake_ec) ThrowDeadline(handshake_ec, "TLS handshake", budgets_.connect);
    CheckCancel(cancel_token);

    beast::http::request<beast::http::string_body> req(
        beast::http::verb::get, std::string(parts.target()), 11);
    AddHeaders(req, headers);
    req.set(beast::http::field::host, std::string(parts.address()));

    beast::get_lowest_layer(ssl_stream).expires_after(budgets_.write_idle);
    beast::error_code write_ec;
    co_await beast::http::async_write(
        ssl_stream, req, net::redirect_error(net::use_awaitable, write_ec));
    if (write_ec) ThrowDeadline(write_ec, "request write", budgets_.write_idle);
    CheckCancel(cancel_token);

    beast::flat_buffer buffer;
    beast::http::response<beast::http::string_body> res;
    beast::get_lowest_layer(ssl_stream).expires_after(budgets_.read_idle);
    beast::error_code read_ec;
    co_await beast::http::async_read(
        ssl_stream, buffer, res, net::redirect_error(net::use_awaitable, read_ec));
    if (read_ec) ThrowDeadline(read_ec, "response read", budgets_.read_idle);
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
  if (connect_ec) ThrowDeadline(connect_ec, "connect", budgets_.connect);

  beast::http::request<beast::http::string_body> req(
      beast::http::verb::get, std::string(parts.target()), 11);
  AddHeaders(req, headers);
  req.set(beast::http::field::host, std::string(parts.address()));

  stream.expires_after(budgets_.write_idle);
  beast::error_code write_ec;
  co_await beast::http::async_write(
      stream, req, net::redirect_error(net::use_awaitable, write_ec));
  if (write_ec) ThrowDeadline(write_ec, "request write", budgets_.write_idle);
  CheckCancel(cancel_token);

  beast::flat_buffer buffer;
  beast::http::response<beast::http::string_body> res;
  stream.expires_after(budgets_.read_idle);
  beast::error_code read_ec;
  co_await beast::http::async_read(
      stream, buffer, res, net::redirect_error(net::use_awaitable, read_ec));
  if (read_ec) ThrowDeadline(read_ec, "response read", budgets_.read_idle);
  CheckCancel(cancel_token);

  const unsigned status = res.result_int();
  if (status >= 400) {
    ThrowStatus(status, url, res.body(), HeaderOf(res, beast::http::field::retry_after));
  }
  co_return Response{status, std::move(res.body())};
}


boost::asio::awaitable<Response> BeastHttpClient::StreamRequestAsync(
    HttpMethod method, const std::string& url, const std::string& body,
    const std::vector<std::string>& headers, boost::asio::io_context& ioc,
    CancellationToken cancel_token, ResponseHeaderCallback header_cb) {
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
  if (connect_ec) ThrowDeadline(connect_ec, "connect", budgets_.connect);
  CheckCancel(cancel_token);

  std::unique_ptr<beast::ssl_stream<beast::tcp_stream>> ssl_stream;
  if (use_ssl) {
    ssl_stream = std::make_unique<beast::ssl_stream<beast::tcp_stream>>(std::move(stream), ssl_ctx_);
    ConfigureSslStream(*ssl_stream, parts.address());
    beast::get_lowest_layer(*ssl_stream).expires_after(budgets_.connect);
    beast::error_code handshake_ec;
    co_await ssl_stream->async_handshake(
        net::ssl::stream_base::client, net::redirect_error(net::use_awaitable, handshake_ec));
    if (handshake_ec) ThrowDeadline(handshake_ec, "TLS handshake", budgets_.connect);
    CheckCancel(cancel_token);
  }

  beast::http::request<beast::http::string_body> req(verb, std::string(parts.target()), 11);
  ApplyHeaders(req, std::string(parts.address()), body, headers);

  if (use_ssl) {
    beast::get_lowest_layer(*ssl_stream).expires_after(budgets_.write_idle);
    beast::error_code write_ec;
    co_await beast::http::async_write(
        *ssl_stream, req, net::redirect_error(net::use_awaitable, write_ec));
    if (write_ec) ThrowDeadline(write_ec, "request write", budgets_.write_idle);
  } else {
    stream.expires_after(budgets_.write_idle);
    beast::error_code write_ec;
    co_await beast::http::async_write(
        stream, req, net::redirect_error(net::use_awaitable, write_ec));
    if (write_ec) ThrowDeadline(write_ec, "request write", budgets_.write_idle);
  }

  beast::flat_buffer buffer;
  beast::http::response_parser<beast::http::string_body> parser;
  parser.body_limit(64 * 1024 * 1024);

  if (use_ssl) {
    beast::get_lowest_layer(*ssl_stream).expires_after(budgets_.header_idle);
    beast::error_code header_ec;
    co_await beast::http::async_read_header(
        *ssl_stream, buffer, parser, net::redirect_error(net::use_awaitable, header_ec));
    if (header_ec) ThrowDeadline(header_ec, "response header", budgets_.header_idle);
  } else {
    stream.expires_after(budgets_.header_idle);
    beast::error_code header_ec;
    co_await beast::http::async_read_header(
        stream, buffer, parser, net::redirect_error(net::use_awaitable, header_ec));
    if (header_ec) ThrowDeadline(header_ec, "response header", budgets_.header_idle);
  }

  const unsigned status = parser.get().result_int();
  if (header_cb) {
    for (const auto& field : parser.get()) {
      header_cb(std::string(field.name_string()), std::string(field.value()));
    }
  }

  // A cancel that arrives while the body is in flight is left for the caller: the turn keeps
  // what already arrived rather than losing it here.
  while (!parser.is_done()) {
    if (use_ssl) {
      beast::get_lowest_layer(*ssl_stream).expires_after(budgets_.stream_idle);
      beast::error_code body_ec;
      co_await beast::http::async_read_some(
          *ssl_stream, buffer, parser, net::redirect_error(net::use_awaitable, body_ec));
      if (body_ec) ThrowDeadline(body_ec, "response body", budgets_.stream_idle);
    } else {
      stream.expires_after(budgets_.stream_idle);
      beast::error_code body_ec;
      co_await beast::http::async_read_some(
          stream, buffer, parser, net::redirect_error(net::use_awaitable, body_ec));
      if (body_ec) ThrowDeadline(body_ec, "response body", budgets_.stream_idle);
    }
  }

  if (use_ssl) {
    beast::error_code ec;
    beast::get_lowest_layer(*ssl_stream).socket().shutdown(tcp::socket::shutdown_both, ec);
  } else {
    beast::error_code ec;
    stream.socket().shutdown(tcp::socket::shutdown_both, ec);
  }

  if (status >= 400) {
    ThrowStatus(status, url, parser.get().body(),
                HeaderOf(parser.get(), beast::http::field::retry_after));
  }
  co_return Response{status, parser.get().body()};
}

}  // namespace pu::http
