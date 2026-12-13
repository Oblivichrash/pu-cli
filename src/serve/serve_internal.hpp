// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/cancel.hpp"
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/json.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>


#include "pu/runtime/runtime.hpp"

namespace pu::serve::detail {

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

using Attachment = Runtime::Attachment;

class SessionRunner;

std::string PeerAddress(tcp::socket& socket, beast::error_code& ec);
bool IsLoopback(const std::string& address);

enum class Audience { kAnyone, kLoopback };

enum class Admission { kAllowed, kNotFromHere };

Admission Admit(Audience audience, const std::string& address);

struct Call {
  std::string query;
  Runtime& runtime;
  std::string address;
  bool loopback = false;
  std::uint16_t port = 0;
};

using Handler = boost::json::value (*)(Call& call, const boost::json::value& body);

struct Route {
  std::string_view target;
  http::verb method;
  Handler handler;
  std::string_view key;
  Audience audience;
  unsigned status;
  bool has_body;
};

std::span<const Route> HttpRoutes();

void DispatchHttpRequest(Runtime& runtime, std::mutex& io_mutex,
                         http::request<http::string_body>&& req,
                         http::response<http::string_body>& res, const std::string& peer,
                         std::uint16_t port);

std::filesystem::path ExecutableDir();

const std::string& GetWebDir();

class WebSocketConnection : public std::enable_shared_from_this<WebSocketConnection> {
 public:
  WebSocketConnection(tcp::socket socket, net::strand<net::io_context::executor_type> strand,
                      Runtime& runtime, SessionRunner& runner);
  ~WebSocketConnection() = default;

  void Start(http::request<http::string_body> req);
  void Send(boost::json::value frame);
  void SendText(std::shared_ptr<const std::string> text);

  void Close();

  tcp::socket& mutable_socket() { return ws_.next_layer(); }

  const std::string& ClientId() const { return client_id_; }

  bool AttachedToPage() const { return attached_.load(std::memory_order_acquire); }
  void AttachToPage() { attached_.store(true, std::memory_order_release); }
  void DetachFromPage() { attached_.store(false, std::memory_order_release); }
  bool Closed() const { return closed_.load(std::memory_order_acquire); }

 private:
  void DoRead();
  void OnRead(beast::error_code ec, std::size_t bytes);
  void HandleMessage(const boost::json::value& jv);
  void DoWrite();
  void OnWrite(beast::error_code ec, std::size_t bytes);
  void SendPendingThenClose();
  void Finish();

  void StartRelay(http::request<http::string_body> req);
  void RelayConnectUpstream();
  void RelayDeclareTools();
  void RelayReadPage();
  bool RelayInterceptPageFrame(const std::string& frame);
  void RelayReadUpstream();
  void RelayRecordEvent(const boost::json::value& ev);
  void RelayRecordAssistantReply();
  void RelayCommitUserAudio();
  void RelayRunFunctionCall(const std::string& name, const std::string& args_json,
                            const std::string& call_id);
  void RelaySendUpstream(std::string frame);
  void RelayDoWriteUpstream();
  void RelaySendPage(std::string frame);
  void RelayDoWritePage();
  void RelayFail(const std::string& where, const std::string& message);

  websocket::stream<tcp::socket> ws_;
  net::strand<net::io_context::executor_type> strand_;
  Runtime& runtime_;
  SessionRunner& runner_;
  beast::flat_buffer read_buffer_;
  std::deque<std::shared_ptr<const std::string>> write_queue_;
  std::string client_id_;
  bool writing_ = false;
  std::atomic<bool> closed_{false};
  std::atomic<bool> attached_{false};
  bool close_after_write_ = false;

  std::optional<websocket::stream<tcp::socket>> upstream_;
  beast::flat_buffer relay_page_buf_;
  beast::flat_buffer relay_upstream_buf_;
  bool relaying_ = false;
  std::string relay_reply_text_;
  std::string relay_input_pcm_;
  std::string relay_call_id_;
  std::string relay_call_name_;
  std::string relay_call_args_;
  bool relay_call_pending_ = false;
  std::mutex relay_approval_mtx_;
  std::condition_variable relay_approval_cv_;
  bool relay_approval_answered_ = false;
  bool relay_approval_allowed_ = false;
  std::string relay_approval_note_;
  std::deque<std::shared_ptr<const std::string>> upstream_write_queue_;
  bool upstream_writing_ = false;
  std::deque<std::shared_ptr<const std::string>> page_write_queue_;
  bool page_writing_ = false;
};

class SessionRunner {
 public:
  SessionRunner(Runtime& runtime);
  ~SessionRunner();

  SessionRunner(const SessionRunner&) = delete;
  SessionRunner& operator=(const SessionRunner&) = delete;

  void Submit(std::string text, std::vector<Attachment> attachments,
              std::shared_ptr<WebSocketConnection> conn);
  void Stop();

  void CancelTurn();

  bool Attach(const std::shared_ptr<WebSocketConnection>& conn);
  void Detach(const std::shared_ptr<WebSocketConnection>& conn);

  struct TurnRecord {
    std::string id;
    bool finished = false;
    boost::json::object state;
  };
  std::shared_ptr<TurnRecord> RecordOf(const std::string& turn_id) const;
  std::mutex& FrameMutex() const { return frame_mutex_; }

 private:
  struct Job {
    std::string text;
    std::vector<Attachment> attachments;
    std::shared_ptr<WebSocketConnection> conn;
    std::string turn_id;
  };
  void WorkerMain();
  void RunJob(Job& job);
  void ReportFailedTurn(const Job& job, const std::string& reason);
  void RequestCancel(bool by_page);
  std::deque<boost::json::object> SnapshotsForNextPage() const;
  mutable std::mutex turns_mutex_;
  mutable std::mutex frame_mutex_;
  std::deque<std::shared_ptr<TurnRecord>> turns_;
  static constexpr std::size_t kTurnsKept = 8;
  void AppendFrame(boost::json::value frame);
  void FinishTurn();

  struct Tokens {
    CancelToken cancel;

  };
  Tokens CurrentTokens() const;

  Runtime& runtime_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<Job> jobs_;
  bool stopping_ = false;
  bool running_ = false;
  std::thread worker_;

  std::mutex attach_mutex_;
  std::weak_ptr<WebSocketConnection> attached_;

  mutable std::mutex turn_mutex_;
  CancelToken cancel_token_;

  std::atomic<bool> cancel_requested_{false};
};

}  // namespace pu::serve::detail
