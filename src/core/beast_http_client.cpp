// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/beast_http_client.hpp"
#include "pu/core/cancel.hpp"
#include "pu/core/json.hpp"
#include "pu/core/logging.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/status_error.hpp"
#include "pu/core/text.hpp"
#include "core/url.hpp"
#include "pu/llm/error.hpp"
#include "pu/core/error.hpp"
#include "pu/net/error.hpp"
#include <system_error>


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
      throw std::system_error{::pu::net::errc::tls_failed, "cannot set the TLS server name"};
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
  if (bio == nullptr) throw std::system_error{::pu::net::errc::tls_failed, "cannot read the TLS certificate"};
  X509* cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
  BIO_free(bio);
  if (cert == nullptr) throw std::system_error{::pu::net::errc::tls_failed, "cannot parse the TLS certificate"};
  const int added = X509_STORE_add_cert(SSL_CTX_get_cert_store(ssl_ctx_.native_handle()), cert);
  X509_free(cert);
  if (added != 1) throw std::system_error{::pu::net::errc::tls_failed, "cannot trust the TLS certificate"};
}

void BeastHttpClient::CheckCancel(CancelToken token) const {
  if (token && token->load(std::memory_order_acquire)) {
    throw std::system_error{core::errc::cancelled, "the request was cancelled"};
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

// The one door a foreign code passes through. Boost.Beast and asio carry their own
// categories; this file is where they are read into pu::net, and no other call site has to
// know a library's name. The read is default_error_condition(), so a library added later
// that answers in std::errc terms needs no line here; one that answers with its own
// conditions does.
std::error_code TranslateNetCode(const beast::error_code& ec) {
  const std::error_condition generic = ec.default_error_condition();
  switch (static_cast<std::errc>(generic.value())) {
    case std::errc::timed_out:
      return pu::net::errc::timed_out;
    case std::errc::connection_refused:
    case std::errc::connection_reset:
    case std::errc::connection_aborted:
    case std::errc::host_unreachable:
    case std::errc::network_unreachable:
    case std::errc::broken_pipe:
    case std::errc::not_connected:
      return pu::net::errc::unreachable;
    case std::errc::operation_canceled:
      return pu::core::errc::cancelled;
    case std::errc::interrupted:
      return pu::core::errc::interrupted;
    default:
      return pu::net::errc::unreachable;
  }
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

// The one door a foreign code passes through. Boost.Beast and asio carry their own
// categories; this file is where they are read into pu::net, and no other call site has to
// know a library's name. Beast's timeout answers default_error_condition() with its own
// condition rather than a std::errc, so the budget -- a fact only this file holds -- is
// what makes the timeout call.
[[noreturn]] inline void ThrowDeadline(const beast::error_code& ec, const char* what,
                                       std::chrono::milliseconds budget) {
  const bool timed_out = ec == beast::error::timeout;
  const std::error_code net_code = timed_out ? std::error_code(pu::net::errc::timed_out)
                                             : TranslateNetCode(ec);
  throw std::system_error(net_code,
                          std::string("HTTP ") + what +
                              (timed_out ? " timed out after " + BudgetText(budget)
                                         : " failed: " + ec.message()));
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
  if (ec) ThrowDeadline(ec, "write", budget);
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
  if (ec) ThrowDeadline(ec, "read", budgets.read_idle);
  return res;
}

template <typename Stream>
class BodyStream {
 public:
  BodyStream(net::io_context& ioc, Stream& stream, beast::flat_buffer& buffer,
             WriteCallback& write_cb, std::string& error_body, CancelToken cancel_token)
      : ioc_(ioc),
        stream_(stream),
        buffer_(buffer),
        write_cb_(write_cb),
        error_body_(error_body),
        cancel_token_(cancel_token) {
    parser_.body_limit(64 * 1024 * 1024);
  }

  unsigned Read() {
    ioc_.restart();
    ReadHeader();
    ioc_.run();
    if (reported_) ThrowDeadline(reported_, "read", budgets_.stream_idle);
    if (is_error_) error_body_ = std::move(collected_);
    return status_;
  }

 private:
  void Arm() { beast::get_lowest_layer(stream_).expires_after(budgets_.stream_idle); }

  void ReadHeader() {
    Arm();
    beast::http::async_read_header(
        stream_, buffer_, parser_, [this](beast::error_code ec, std::size_t) {
          if (ec) {
            reported_ = ec;
            return;
          }
          status_ = parser_.get().result_int();
          is_error_ = status_ >= 400;
          if (is_error_) retry_after_ = HeaderOf(parser_.get(), beast::http::field::retry_after);
          ReadPiece();
        });
  }

  void ReadPiece() {
    if (parser_.is_done()) return;

    parser_.get().body().data = piece_;
    parser_.get().body().size = sizeof(piece_);
    Arm();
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
  std::string& error_body_;
  std::string retry_after_;
  CancelToken cancel_token_;
  beast::http::response_parser<beast::http::buffer_body> parser_;
  char piece_[16 * 1024];
  std::string collected_;
  beast::error_code reported_;
  unsigned status_ = 0;
  bool is_error_ = false;
  bool refused_ = false;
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
  spdlog::warn("vendor rejected the request:{}{}", detail,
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
  const std::error_code kind =
      status == 408 || status == 429 ? std::error_code(::pu::llm::errc::rate_limited)
      : status >= 500                ? std::error_code(::pu::llm::errc::provider_unavailable)
                                     : std::error_code(::pu::llm::errc::provider_refused);
  if (!body.empty()) spdlog::debug("HTTP {} error body: {}", status, body);
  throw StatusError(kind, status, SummarizeErrorBody(body), url, body, retry_after);
}

}  // namespace

http::Response BeastHttpClient::Get(const std::string& url,
                                    const std::vector<std::string>& headers) {
  const auto parts = http::Url::Parse(url);
  if (parts.is_http() && !parts.is_loopback()) {
    throw std::system_error{pu::net::errc::invalid_request, "refusing a plaintext http request to " + std::string(parts.address())};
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
    WriteWithDeadline(ioc, ssl_stream, req, budgets_.read_idle);
    res = ReadWithDeadline(ioc, ssl_stream, buffer, budgets_);
    beast::error_code ec;
    beast::get_lowest_layer(ssl_stream).socket().shutdown(tcp::socket::shutdown_both, ec);
  } else {
    WriteWithDeadline(ioc, stream, req, budgets_.read_idle);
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
                                     WriteCallback write_cb, CancelToken cancel_token) {
  const beast::http::verb verb =
      method == HttpMethod::kGet ? beast::http::verb::get : beast::http::verb::post;
  auto start = std::chrono::steady_clock::now();

  try {
    CheckCancel(cancel_token);

    const auto parts = http::Url::Parse(url);
  if (parts.is_http() && !parts.is_loopback()) {
    throw std::system_error{pu::net::errc::invalid_request, "refusing a plaintext http request to " + std::string(parts.address())};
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
      WriteWithDeadline(ioc, ssl_stream, req, budgets_.stream_idle);
      CheckCancel(cancel_token);

      beast::flat_buffer buffer;
      BodyStream<decltype(ssl_stream)> reader(ioc, ssl_stream, buffer, write_cb, error_body,
                                         cancel_token);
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
      WriteWithDeadline(ioc, stream, req, budgets_.stream_idle);
      CheckCancel(cancel_token);

      beast::flat_buffer buffer;
      BodyStream<beast::tcp_stream> reader(ioc, stream, buffer, write_cb, error_body,
                                         cancel_token);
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

}  // namespace pu::http
