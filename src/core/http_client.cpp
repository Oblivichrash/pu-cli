// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/http_client.hpp"

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/use_future.hpp>

namespace pu::http {

std::string BearerHeader(const std::string& api_key) {
  return api_key.empty() ? std::string{} : "Authorization: Bearer " + api_key;
}

unsigned HttpClient::StreamRequest(HttpMethod method, const std::string& url,
                                   const std::string& body,
                                   const std::vector<std::string>& headers,
                                   std::function<size_t(char*, size_t)> write_cb,
                                   CancellationToken cancel_token,
                                   std::function<void(const std::string&, const std::string&)> header_cb) {
  boost::asio::io_context ioc;
  auto done = boost::asio::co_spawn(
      ioc,
      [&]() -> boost::asio::awaitable<unsigned> {
        co_return co_await StreamRequestAsync(method, url, body, headers, std::move(write_cb),
                                              ioc, cancel_token, std::move(header_cb));
      },
      boost::asio::use_future);
  ioc.run();
  return done.get();
}

unsigned HttpClient::PostStream(
    const std::string& url, const std::string& body,
    const std::vector<std::string>& headers,
    std::function<size_t(char*, size_t)> write_cb,
    CancellationToken cancel_token,
    std::function<void(const std::string&, const std::string&)> header_cb) {
  return StreamRequest(HttpMethod::kPost, url, body, headers, std::move(write_cb),
                       std::move(cancel_token), std::move(header_cb));
}

}  // namespace pu::http
