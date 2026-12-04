// SPDX-License-Identifier: GPL-3.0-only
#pragma once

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

#include "pu/core/base.hpp"
#include "pu/runtime/runtime.hpp"

namespace pu::serve::detail {

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
using tcp = net::ip::tcp;

// The bytes a message carries beside its words. The runtime's own type, named once here so a
// job, the frame that built it and the runner that stores it agree on the shape without any of
// them reaching into `Runtime` for the spelling.
using Attachment = Runtime::Attachment;

class SessionRunner;

// The address a request came from, as far as a socket can name its peer: empty when it cannot.
std::string PeerAddress(tcp::socket& socket, beast::error_code& ec);
// Whether an address is this machine's. A page is the one caller with no credential to present,
// so the address it arrives from is the credential instead.
bool IsLoopback(const std::string& address);

// Who a route answers. A page presents no credential, so the address it arrived from is the one
// it has. The route states which, so adding one answers the question instead of leaving it to a
// comparison of path strings in the dispatcher.
enum class Audience { kAnyone, kLoopback };

// What an audience made of a caller. Two refusals rather than a bool, because they are not the
// same problem and the caller is told which one it hit: this server does not answer this route
// from that address, or it answers this route nowhere.
enum class Admission { kAllowed, kNotFromHere };

// Whether this audience admits a caller.
Admission Admit(Audience audience, const std::string& address);

// What a handler computes against. Who called is a parameter like everything else, so a route
// that only answers this machine cannot be written by forgetting to check.
struct Call {
  // Everything after the `?` in the target, so a handler can read a parameter without
  // reaching for the request the dispatcher owns. Empty for a route asked without one.
  std::string query;
  Runtime& runtime;
  // The address the request arrived from, empty when the socket could not name its peer.
  std::string address;
  bool loopback = false;
  // The port this server answers on, which is how it names itself to the page that reached it.
  std::uint16_t port = 0;
};

using Handler = boost::json::value (*)(Call& call, const boost::json::value& body);

// One REST route. Every answer is an object carrying `success`; `key` names the member the
// handler's payload is filed under, and an empty key means the payload is already that object.
struct Route {
  std::string_view target;
  http::verb method;
  Handler handler;
  std::string_view key;
  Audience audience;
  // The status a success answers with.
  unsigned status;
  bool has_body;
};

// The REST routes as the table that answers them: read by the dispatcher, and by the case that
// holds every row's audience and shape. A route that quietly becomes readable from the network
// is then a failing test rather than a sentence in a document nobody re-reads.
std::span<const Route> HttpRoutes();

// `peer` is the address the request came from, and `port` the one this server answers on: the two
// facts a handler cannot read off the runtime, because they belong to the connection rather than
// to the session. They are given here so no handler has to reach for the socket.
void DispatchHttpRequest(Runtime& runtime, std::mutex& io_mutex,
                         http::request<http::string_body>&& req,
                         http::response<http::string_body>& res, const std::string& peer,
                         std::uint16_t port);

// The directory the running executable lives in, or empty when it cannot be determined. Kept
// beside the request dispatch so the web/ lookup above it and its tests agree on one answer.
std::filesystem::path ExecutableDir();

// Where the web assets live. Honours PU_WEB_DIR, then searches beside the executable, then the
// usual install locations, and finally falls back to ./web.
const std::string& GetWebDir();

class WebSocketConnection : public std::enable_shared_from_this<WebSocketConnection> {
 public:
  WebSocketConnection(tcp::socket socket, net::strand<net::io_context::executor_type> strand,
                      Runtime& runtime, SessionRunner& runner);
  ~WebSocketConnection() = default;

  void Start(http::request<http::string_body> req);
  void Send(boost::json::value frame);
  // The same frame already serialised, for a caller that built the wire form itself.
  void SendText(std::shared_ptr<const std::string> text);

  // Close from any thread: the stream belongs to its strand, so the teardown is posted there.
  void Close();

  tcp::socket& mutable_socket() { return ws_.next_layer(); }

  // The tab's own name for itself, read from `?client=` on the upgrade. Empty when the client
  // did not name one, which makes every such connection a page of its own.
  const std::string& ClientId() const { return client_id_; }

  // Both flags are read from another connection's strand when a page takes the session over,
  // so they are atomic rather than plain.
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

  // The state of one turn, not the frames that built it. A page that was not attached while the
  // turn ran is handed this in `Attach` and draws it in place of whatever it had, so the same
  // turn handed over twice is drawn once. Replaying the frames instead would append a second
  // copy: those frames are the process, and a process is not idempotent.
  //
  // `state` is the snapshot payload and nothing else -- the same fields the live frames carry,
  // folded together by `AppendFrame`. A field is written there and nowhere else, so a new frame
  // type is added in one place.
  struct TurnRecord {
    std::string id;
    bool finished = false;
    boost::json::object state;
  };
  // The record for `turn_id`, or nullptr when it is no longer kept. The shared_ptr is the
  // record itself: a reader reads `state` under `frame_mutex_`, which is also the lock the
  // worker writes it under.
  std::shared_ptr<TurnRecord> RecordOf(const std::string& turn_id) const;
  std::mutex& FrameMutex() const { return frame_mutex_; }

 private:
  struct Job {
    std::string text;
    // What the message carries beside its words, in the order the page listed it. Empty for a
    // message that is only words, which is most of them; the runner refuses one this cannot
    // store rather than sending a prompt whose picture went missing.
    std::vector<Attachment> attachments;
    std::shared_ptr<WebSocketConnection> conn;
    // The turn this job runs, so its record can be found while it is still being written.
    std::string turn_id;
  };
  void WorkerMain();
  // One turn, run inside a boundary the worker puts around it: an error here ends the turn,
  // not the server.
  void RunJob(Job& job);
  // Answers a turn that did not finish on its own, so a page waiting on it is not left open.
  void ReportFailedTurn(const Job& job, const std::string& reason);
  // `by_page` is whether the page asked for this, which decides if the turn still answers.
  void RequestCancel(bool by_page);
  // The snapshots a page attaching now should be handed: the turn in flight and the last
  // finished one, so a reply that arrived with nobody watching is drawn without a reload.
  std::deque<boost::json::object> SnapshotsForNextPage() const;
  // The turn in flight and the last few finished ones, newest last. Bounded so a long-lived
  // server does not keep every byte it ever sent; an older turn is still readable from
  // /api/history, which carries the result rather than the stream.
  //
  // `turns_mutex_` guards the list itself (which records exist). `frame_mutex_` guards the
  // state inside one record, since a reader reads it while the worker writes. Taken in that
  // order where both are needed, which is what `SnapshotsForNextPage` does.
  mutable std::mutex turns_mutex_;
  mutable std::mutex frame_mutex_;
  std::deque<std::shared_ptr<TurnRecord>> turns_;
  static constexpr std::size_t kTurnsKept = 8;
  void AppendFrame(boost::json::value frame);
  void FinishTurn();

  // The one token pair a turn runs under, swapped in when the job starts and out when it
  // ends. A socket that attaches mid-turn takes a copy and flips the same flags, so a page
  // that reconnects can still cancel or stop what its previous socket started.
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

  // A `cancel` frame is the page asking for its turn to stop, which still ends with `done`.
  // A turn cancelled because its page went away reports nothing at all.
  std::atomic<bool> cancel_requested_{false};
};

}  // namespace pu::serve::detail
