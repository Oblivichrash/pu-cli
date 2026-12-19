// SPDX-License-Identifier: GPL-3.0-only
#include "mcp/http_transport.hpp"

#include "pu/core/beast_http_client.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <string_view>
#include <utility>

namespace pu::mcp {

namespace {

bool HeaderNamed(const std::string& name, std::string_view wanted) {
  return name.size() == wanted.size() &&
         std::equal(name.begin(), name.end(), wanted.begin(), [](char a, char b) {
           return std::tolower(static_cast<unsigned char>(a)) ==
                  std::tolower(static_cast<unsigned char>(b));
         });
}

}  // namespace

HttpTransport::HttpTransport(std::string url, std::map<std::string, std::string> headers)
    : url_(std::move(url)), headers_(std::move(headers)) {}

HttpTransport::~HttpTransport() { Stop(); }

bool HttpTransport::Start(MessageCallback on_message) {
  if (running_) return true;
  on_message_ = std::move(on_message);
  stopping_ = false;

  http_.SetInterruptChecker([this] {
    return stopping_.load(std::memory_order_acquire);
  });

  running_ = true;
  worker_ = std::thread(&HttpTransport::WorkerLoop, this);
  return true;
}

void HttpTransport::Stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
    stopping_ = true;
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
}

bool HttpTransport::WriteLine(const std::string& line) {
  if (!running_) return false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push(line);
  }
  cv_.notify_one();
  return true;
}

std::vector<std::string> HttpTransport::BuildHeaders() const {
  std::vector<std::string> headers;
  headers.reserve(headers_.size() + 4);
  headers.push_back("Content-Type: application/json");
  headers.push_back("Accept: application/json, text/event-stream");
  for (const auto& [key, value] : headers_) {
    headers.push_back(key + ": " + value);
  }
  if (!session_id_.empty()) {
    headers.push_back("Mcp-Session-Id: " + session_id_);
    headers.push_back("MCP-Protocol-Version: " + std::string(kMcpProtocolVersion));
  }
  return headers;
}

void HttpTransport::DispatchChunk(const char* data, size_t size) {
  leftover_.append(data, size);
  size_t pos = 0;
  while ((pos = leftover_.find('\n')) != std::string::npos) {
    std::string line = leftover_.substr(0, pos);
    leftover_.erase(0, pos + 1);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    EmitLine(line);
  }
}

void HttpTransport::EmitLine(const std::string& line) {
  if (line.empty()) return;

  std::string payload;
  if (line.rfind("data:", 0) == 0) {
    payload = line.substr(5);
    if (!payload.empty() && payload[0] == ' ') payload.erase(0, 1);
    if (payload == "[DONE]") return;
  } else if (line.rfind("event:", 0) == 0 || line.rfind("id:", 0) == 0 ||
             line.rfind("retry:", 0) == 0) {
    return;
  } else {
    payload = line;
  }

  if (payload.empty()) return;
  if (on_message_) on_message_(payload);
}

void HttpTransport::WorkerLoop() {
  std::unique_lock<std::mutex> lock(mutex_);
  while (running_) {
    cv_.wait(lock, [this] { return !running_ || !queue_.empty(); });
    if (!running_) break;

    std::string body = std::move(queue_.front());
    queue_.pop();
    lock.unlock();

    try {
      auto headers = BuildHeaders();
      http_.PostStream(url_, body, headers,
                       [this](char* data, size_t size) -> size_t {
                         DispatchChunk(data, size);
                         return size;
                       },
                      CancellationToken::None(),
                       [this](const std::string& name, const std::string& value) {
                         if (HeaderNamed(name, "mcp-session-id") && !value.empty())
                           session_id_ = value;
                       });
      if (!leftover_.empty()) {
        EmitLine(leftover_);
        leftover_.clear();
      }
    } catch (const std::exception& e) {
      if (!stopping_) {
        spdlog::error("MCP HTTP request to '{}' failed: {}", url_, e.what());
      }
    }

    lock.lock();
  }
}

}  // namespace pu::mcp
