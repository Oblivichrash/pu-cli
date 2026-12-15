// SPDX-License-Identifier: GPL-3.0-only


#include "serve/serve_internal.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/json.hpp>
#include <spdlog/spdlog.h>

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "pu/core/json.hpp"

#include "core/url.hpp"
#include "pu/llm/transcribe.hpp"

namespace pu::serve::detail {

namespace beast = boost::beast;
namespace websocket = beast::websocket;

namespace {

std::string ClientIdFromTarget(std::string_view target) {
  const auto query = target.find('?');
  if (query == std::string_view::npos) return {};
  std::string_view rest = target.substr(query + 1);
  constexpr std::string_view kKey = "client=";
  while (!rest.empty()) {
    const auto end = rest.find('&');
    const std::string_view pair = rest.substr(0, end);
    if (pair.substr(0, kKey.size()) == kKey) return std::string(pair.substr(kKey.size()));
    if (end == std::string_view::npos) break;
    rest = rest.substr(end + 1);
  }
  return {};
}

}  // namespace

std::string Base64Decode(std::string_view text) {
  static const std::string digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  int acc = 0;
  int bits = 0;
  for (const char c : text) {
    if (c == '=' || c == '\n' || c == '\r') continue;
    const auto pos = digits.find(c);
    if (pos == std::string::npos) continue;
    acc = (acc << 6) | static_cast<int>(pos);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<char>((acc >> bits) & 0xFF));
    }
  }
  return out;
}

std::string WavFor(const std::string& pcm, int rate) {
  const std::size_t data_size = pcm.size();
  const std::uint32_t byte_rate = static_cast<std::uint32_t>(rate) * 2u;
  std::string wav;
  wav.reserve(44 + data_size);
  wav += "RIFF";
  {
    const std::uint32_t v = static_cast<std::uint32_t>(36 + data_size);
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  wav += "WAVEfmt ";
  {
    const std::uint32_t v = 16;
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  {
    const std::uint16_t fmt = 1, ch = 1;
    wav.append(reinterpret_cast<const char*>(&fmt), 2);
    wav.append(reinterpret_cast<const char*>(&ch), 2);
    wav.append(reinterpret_cast<const char*>(&rate), 4);
    wav.append(reinterpret_cast<const char*>(&byte_rate), 4);
    const std::uint16_t align = 2, bits = 16;
    wav.append(reinterpret_cast<const char*>(&align), 2);
    wav.append(reinterpret_cast<const char*>(&bits), 2);
  }
  wav += "data";
  {
    const std::uint32_t v = static_cast<std::uint32_t>(data_size);
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  wav += pcm;
  return wav;
}

WebSocketConnection::WebSocketConnection(tcp::socket socket,
                                         net::strand<net::io_context::executor_type> strand,
                                         Runtime& runtime, SessionRunner& runner)
    : ws_(std::move(socket)), strand_(std::move(strand)), runtime_(runtime), runner_(runner) {}

void WebSocketConnection::Start(http::request<http::string_body> req) {
  if (req.target().starts_with("/v1/realtime")) {
    StartRelay(std::move(req));
    return;
  }
  auto self = shared_from_this();
  client_id_ = ClientIdFromTarget(req.target());
  ws_.set_option(websocket::stream_base::timeout{
      .handshake_timeout = std::chrono::seconds(30),
      .idle_timeout = std::chrono::seconds(30),
      .keep_alive_pings = true,
  });
  ws_.async_accept(req, net::bind_executor(strand_, [self](beast::error_code ec) {
                     if (ec) {
                       spdlog::warn("WebSocket accept error: {}", ec.message());
                       self->Finish();
                       return;
                     }
                     if (!self->runner_.Attach(self)) {
                       self->Send({{"type", "busy"},
                                   {"payload",
                                    {{"text", "This session is already open in another page."}}}});
                       self->SendPendingThenClose();
                       return;
                     }
                     self->AttachToPage();
                     self->DoRead();
                   }));
}

void WebSocketConnection::Close() {
  auto self = shared_from_this();
  net::post(strand_, [self] { self->Finish(); });
}

void WebSocketConnection::SendPendingThenClose() {
  auto self = shared_from_this();
  net::post(strand_, [self] {
    if (!self->writing_ && !self->write_queue_.empty()) self->DoWrite();
    self->close_after_write_ = true;
    if (!self->writing_) self->Finish();
  });
}

void WebSocketConnection::Send(boost::json::value frame) {
  SendText(std::make_shared<const std::string>(boost::json::serialize(frame)));
}

void WebSocketConnection::SendText(std::shared_ptr<const std::string> text) {
  auto self = shared_from_this();
  net::post(strand_, [self, text] {
    if (self->closed_) return;
    self->write_queue_.push_back(text);
    if (!self->writing_) self->DoWrite();
  });
}

void WebSocketConnection::DoRead() {
  read_buffer_.consume(read_buffer_.size());
  auto self = shared_from_this();
  ws_.async_read(read_buffer_, net::bind_executor(strand_, [self](beast::error_code ec,
                                                                  std::size_t bytes) {
                   self->OnRead(ec, bytes);
                 }));
}

void WebSocketConnection::OnRead(beast::error_code ec, std::size_t) {
  if (ec) {
    if (ec != websocket::error::closed && ec != net::error::operation_aborted) {
      spdlog::warn("WebSocket read error: {}", ec.message());
    }
    Finish();
    return;
  }

  const std::string text = beast::buffers_to_string(read_buffer_.data());
  boost::json::value jv;
  try {
    jv = boost::json::parse(text);
  } catch (const boost::system::system_error& e) {
    Send({{"type", "error"}, {"payload", {{"text", std::string("Invalid JSON: ") + e.what()}}}});
    DoRead();
    return;
  }

  if (jv.is_object()) {
    try {
      HandleMessage(jv);
    } catch (const std::exception& e) {
      spdlog::warn("WebSocket message error: {}", e.what());
    }
  }
  DoRead();
}

void WebSocketConnection::HandleMessage(const boost::json::value& jv) {
  const std::string type = json::ValueOrDefault<std::string>(jv, "type", "");
  const auto payload =
      json::ValueOrDefault<boost::json::value>(jv, "payload", boost::json::object{});

  if (type == "run") {
    const std::string text = json::ValueOrDefault<std::string>(payload, "text", "");
    std::vector<Attachment> attachments;
    for (const boost::json::value& entry :
         json::ValueOrDefault<boost::json::array>(payload, "attachments", {})) {
      if (!entry.is_string()) continue;
      const auto buffer = runtime_.Pager().FindPayload(std::string(entry.as_string()));
      if (buffer == nullptr) continue;
      Attachment attachment;
      attachment.kind = buffer->media_type().starts_with("image/") ? BlockKind::kImage
                                                                  : BlockKind::kFile;
      attachment.media_type = buffer->media_type();
      attachment.name = buffer->name();
      attachment.bytes = buffer->payload();
      attachments.push_back(std::move(attachment));
    }
    if (!text.empty() || !attachments.empty()) {
      runner_.Submit(text, std::move(attachments), shared_from_this());
    }
    return;
  }
  if (type == "cancel") {
    runner_.CancelTurn();
    return;
  }
  if (type == "resolve_approval") {
    const bool allow = json::ValueOrDefault<bool>(payload, "allow", false);
    const std::string note = json::ValueOrDefault<std::string>(payload, "text", "");
    runtime_.ResolveApproval(allow, note);
    return;
  }
}

void WebSocketConnection::DoWrite() {
  if (closed_ || write_queue_.empty()) {
    writing_ = false;
    return;
  }
  writing_ = true;
  auto self = shared_from_this();
  ws_.text(true);
  ws_.async_write(net::buffer(*write_queue_.front()),
                  net::bind_executor(strand_, [self](beast::error_code ec, std::size_t bytes) {
                    self->OnWrite(ec, bytes);
                  }));
}

void WebSocketConnection::OnWrite(beast::error_code ec, std::size_t) {
  writing_ = false;
  if (ec) {
    Finish();
    return;
  }
  write_queue_.pop_front();
  if (write_queue_.empty() && close_after_write_) {
    Finish();
    return;
  }
  DoWrite();
}

void WebSocketConnection::Finish() {
  if (closed_.exchange(true, std::memory_order_acq_rel)) return;
  write_queue_.clear();
  runtime_.AbandonApproval();
  DetachFromPage();
  runner_.Detach(shared_from_this());
  beast::error_code ignore;
  ws_.next_layer().close(ignore);
}


void WebSocketConnection::StartRelay(http::request<http::string_body> req) {
  auto self = shared_from_this();
  relaying_ = true;
  ws_.set_option(websocket::stream_base::timeout{
      .handshake_timeout = std::chrono::seconds(30),
      .idle_timeout = std::chrono::seconds(30),
      .keep_alive_pings = true,
  });
  ws_.write_buffer_bytes(1024 * 1024);
  ws_.async_accept(req, net::bind_executor(strand_, [self](beast::error_code ec) {
                     if (ec) {
                       spdlog::warn("realtime accept error: {}", ec.message());
                       self->Finish();
                       return;
                     }
                     self->RelayConnectUpstream();
                   }));
}

void WebSocketConnection::RelayConnectUpstream() {
  auto self = shared_from_this();
  const auto parts = pu::http::Url::Parse(runtime_.CurrentModelBinding().address);
  if (parts.is_https()) {
    RelayFail("connect", "the endpoint is https; this relay reads ws only");
    return;
  }
  upstream_.emplace(ws_.get_executor());
  upstream_->set_option(websocket::stream_base::timeout{
      .handshake_timeout = std::chrono::seconds(30),
      .idle_timeout = std::chrono::seconds(30),
      .keep_alive_pings = true,
  });
  upstream_->write_buffer_bytes(1024 * 1024);
  const std::string host = std::string(parts.address()) + ":" + std::string(parts.port());
  auto resolver = std::make_shared<tcp::resolver>(strand_);
  resolver->async_resolve(
      parts.address(), parts.port(),
      net::bind_executor(strand_, [self, resolver, host](beast::error_code ec,
                                                          const tcp::resolver::results_type& results) {
        if (ec) {
          self->RelayFail("resolve " + host, ec.message());
          return;
        }
        net::async_connect(
            self->upstream_->next_layer(), results,
            net::bind_executor(self->strand_, [self, host](beast::error_code cec, const tcp::endpoint&) {
              if (cec) {
                self->RelayFail("connect " + host, cec.message());
                return;
              }
              self->upstream_->async_handshake(
                  host, "/v1/realtime",
                  net::bind_executor(self->strand_, [self, host](beast::error_code hec) {
                    if (hec) {
                      self->RelayFail("handshake " + host, hec.message());
                      return;
                    }
                    spdlog::info("realtime relay connected to {}", host);
                    self->RelayDeclareTools();
                  }));
            }));
      }));
}

void WebSocketConnection::RelayDeclareTools() {
  auto self = shared_from_this();
  boost::json::array tools;
  for (const Tool* tool : runtime_.Tools().Tools()) {
    tools.push_back({{"type", "function"},
                     {"name", tool->Name()},
                     {"description", tool->Description()},
                     {"parameters", tool->ParametersSchema()}});
  }
  const std::string body = boost::json::serialize(boost::json::object{
      {"type", "session.update"}, {"session", {{"tools", std::move(tools)}}}});
  upstream_->async_write(net::buffer(body),
                         net::bind_executor(strand_, [self, body](beast::error_code ec, std::size_t) {
                           if (ec) {
                             self->RelayFail("tools declaration", ec.message());
                             return;
                           }
                           spdlog::info("realtime relay declared the workspace tools");
                           self->RelayReadPage();
                           self->RelayReadUpstream();
                         }));
}

void WebSocketConnection::RelayReadPage() {
  if (!relaying_) return;
  auto self = shared_from_this();
  ws_.async_read(relay_page_buf_,
                 net::bind_executor(strand_, [self](beast::error_code ec, std::size_t) {
                   if (ec) {
                     self->RelayFail("page read", ec.message());
                     return;
                   }
                   const bool text = self->ws_.got_text();
                   std::string frame = beast::buffers_to_string(self->relay_page_buf_.data());
                   self->relay_page_buf_.consume(self->relay_page_buf_.size());
                   if (text) {
                     try {
                       const auto ev = boost::json::parse(frame);
                       if (ev.is_object()) {
                         const auto& obj = ev.as_object();
                         const auto type_it = obj.find("type");
                         if (type_it != obj.end() && type_it->value().is_string()) {
                           const std::string type = std::string(type_it->value().as_string());
                           if (type == "resolve_approval") {
                             if (self->RelayInterceptPageFrame(frame)) {
                               self->RelayReadPage();
                               return;
                             }
                           } else if (type == "input_audio_buffer.append") {
                             const auto audio_it = obj.find("audio");
                             if (audio_it != obj.end() && audio_it->value().is_string()) {
                               self->relay_input_pcm_ += Base64Decode(audio_it->value().as_string());
                             }
                           } else if (type == "input_audio_buffer.commit") {
                             self->RelayCommitUserAudio();
                           }
                         }
                       }
                     } catch (const std::exception& e) {
                       spdlog::debug("realtime relay skipped a page frame: {}", e.what());
                     }
                   }
                   self->upstream_->text(text);
                   self->RelaySendUpstream(std::move(frame));
                   self->RelayReadPage();
                 }));
}

// Returns true when the frame was for pu -- an approval answer -- and must not reach the model.
bool WebSocketConnection::RelayInterceptPageFrame(const std::string& frame) {
  boost::system::error_code jec;
  const auto ev = boost::json::parse(frame, jec);
  if (jec || !ev.is_object()) return false;
  const auto& obj = ev.as_object();
  const auto type_it = obj.find("type");
  if (type_it == obj.end() || !type_it->value().is_string()) return false;
  if (type_it->value().as_string() != "resolve_approval") return false;
  boost::json::value allow;
  boost::json::value note;
  const auto payload_it = obj.find("payload");
  if (payload_it != obj.end() && payload_it->value().is_object()) {
    const auto& payload = payload_it->value().as_object();
    const auto allow_it = payload.find("allow");
    if (allow_it != payload.end()) allow = allow_it->value();
    const auto note_it = payload.find("text");
    if (note_it != payload.end()) note = note_it->value();
  }
  {
    std::lock_guard<std::mutex> lock(relay_approval_mtx_);
    relay_approval_answered_ = true;
    relay_approval_allowed_ = allow.is_bool() && allow.as_bool();
    relay_approval_note_ = note.is_string() ? std::string(note.as_string()) : "";
  }
  relay_approval_cv_.notify_all();
  return true;
}

void WebSocketConnection::RelayReadUpstream() {
  if (!relaying_) return;
  auto self = shared_from_this();
  upstream_->async_read(
      relay_upstream_buf_,
      net::bind_executor(strand_, [self](beast::error_code ec, std::size_t) {
        if (ec) {
          self->RelayFail("upstream read", ec.message());
          return;
        }
        const bool text = self->upstream_->got_text();
        std::string frame = beast::buffers_to_string(self->relay_upstream_buf_.data());
        self->relay_upstream_buf_.consume(self->relay_upstream_buf_.size());
        if (text) {
          try {
            self->RelayRecordEvent(boost::json::parse(frame));
          } catch (const std::exception& e) {
            spdlog::debug("realtime relay skipped an unparseable event: {}", e.what());
          }
        }
        self->ws_.text(text);
        self->RelaySendPage(std::move(frame));
        self->RelayReadUpstream();
      }));
}

// The stream is recorded as turns: the reply's words land in the session when the
// response completes. The user's speech is not recorded yet -- the server names no
// transcript for it, and storing the raw audio raises projection questions that the
// audio-block design will answer. A function call in the response hands the turn to
// the workspace's own tools, on a thread of their own: the approval ask must not
// hold the strand that would deliver the page's answer.
void WebSocketConnection::RelayRecordEvent(const boost::json::value& ev) {
  if (!ev.is_object()) return;
  const auto& obj = ev.as_object();
  const auto type_it = obj.find("type");
  if (type_it == obj.end() || !type_it->value().is_string()) return;
  const std::string type = std::string(type_it->value().as_string());
  if (type == "response.output_item.done") {
    const auto item_it = obj.find("item");
    if (item_it == obj.end() || !item_it->value().is_object()) return;
    const auto& item = item_it->value().as_object();
    const auto item_type = item.find("type");
    if (item_type == item.end() || !item_type->value().is_string() ||
        item_type->value().as_string() != "function_call") {
      return;
    }
    const auto read_str = [&item](const char* key) -> std::string {
      const auto it = item.find(key);
      return it != item.end() && it->value().is_string() ? std::string(it->value().as_string()) : "";
    };
    relay_call_id_ = read_str("call_id");
    relay_call_name_ = read_str("name");
    relay_call_args_ = read_str("arguments");
    if (relay_call_args_.empty()) relay_call_args_ = "{}";
    relay_call_pending_ = true;
    return;
  }
  if (type == "response.output_text.done") {
    const auto text_it = obj.find("text");
    if (text_it != obj.end() && text_it->value().is_string()) {
      if (!relay_reply_text_.empty()) relay_reply_text_ += "\n";
      relay_reply_text_ += std::string(text_it->value().as_string());
    }
    return;
  }
  if (type == "response.done") {
    RelayRecordAssistantReply();
    if (relay_call_pending_) {
      relay_call_pending_ = false;
      RelayRunFunctionCall(relay_call_name_, relay_call_args_, relay_call_id_);
    }
    return;
  }
}

void WebSocketConnection::RelayRecordAssistantReply() {
  if (relay_reply_text_.empty()) return;
  auto session = runtime_.DefaultSession();
  if (session == nullptr) return;
  pu::ChatMessage reply;
  reply.role = pu::kAssistantRole;
  reply.output_blocks.push_back(
      pu::OutputBlock{pu::OutputBlock::Kind::kText, relay_reply_text_, {}, {}, {}});
  session->Messages().Append(reply);
  relay_reply_text_.clear();
}

// The user's spoken turn: the accumulated buffer is transcribed through the endpoint's
// own dictation route, the words are shown to the page and recorded as the user's turn.
// The transcription is fast (a one-second clip answers in well under a second), so it
// runs before the commit reaches the model and the turns stay in the right order.
void WebSocketConnection::RelayCommitUserAudio() {
  if (relay_input_pcm_.empty()) return;
  const std::string wav = WavFor(relay_input_pcm_, 16000);
  relay_input_pcm_.clear();
  std::string transcript;
  try {
    transcript = llm::Transcribe(runtime_.CurrentModelBinding(), runtime_.Http(), wav, "audio/wav");
  } catch (const std::exception& e) {
    spdlog::warn("realtime relay could not transcribe the user audio: {}", e.what());
    return;
  }
  if (transcript.empty()) return;
  auto session = runtime_.DefaultSession();
  if (session) {
    pu::ChatMessage spoken;
    spoken.role = pu::kUserRole;
    spoken.content = pu::TextContent(transcript);
    session->Messages().Append(spoken);
  }
  RelaySendPage(boost::json::serialize(boost::json::object{
      {"type", "realtime.user_transcript"}, {"text", transcript}}));
}

void WebSocketConnection::RelayRunFunctionCall(const std::string& name,
                                               const std::string& args_json,
                                               const std::string& call_id) {
  auto self = shared_from_this();
  std::thread([self, name, args_json, call_id] {
    {
      std::lock_guard<std::mutex> lock(self->relay_approval_mtx_);
      self->relay_approval_answered_ = false;
      self->relay_approval_allowed_ = false;
      self->relay_approval_note_.clear();
    }
    const std::string command = name + " " + args_json;
    net::post(self->strand_, [self, command] {
      self->RelaySendPage(boost::json::serialize(boost::json::object{
          {"type", "approval_ask"}, {"payload", {{"command", command}}}}));
    });

    bool allowed = false;
    bool released = false;
    std::string note;
    {
      std::unique_lock<std::mutex> lock(self->relay_approval_mtx_);
      released = self->relay_approval_cv_.wait_for(
          lock, std::chrono::seconds(600),
          [&] { return self->relay_approval_answered_; });
      allowed = released && self->relay_approval_allowed_;
      note = self->relay_approval_note_;
    }
    if (!released) note = "Nobody answered this approval request in time, so the tool did not run.";

    std::string output;
    if (allowed) {
      boost::system::error_code jec;
      const boost::json::value args = boost::json::parse(args_json, jec);
      pu::ToolContext ctx;
      ctx.security = self->runtime_.SecurityPolicy();
      output = self->runtime_.Tools().ExecuteTool(name, jec ? boost::json::value{} : args, ctx);
    } else {
      output = note.empty() ? "the tool call was not approved" : note;
    }

    self->RelaySendUpstream(boost::json::serialize(boost::json::object{
        {"type", "conversation.item.create"},
        {"item", {{"type", "function_call_output"}, {"call_id", call_id}, {"output", output}}}}));
    self->RelaySendUpstream(boost::json::serialize(
        boost::json::object{{"type", "response.create"}}));
  }).detach();
}

void WebSocketConnection::RelaySendUpstream(std::string frame) {
  auto self = shared_from_this();
  net::post(strand_, [self, frame = std::make_shared<const std::string>(std::move(frame))] {
    if (!self->upstream_) return;
    self->upstream_write_queue_.push_back(std::move(frame));
    if (!self->upstream_writing_) self->RelayDoWriteUpstream();
  });
}

void WebSocketConnection::RelayDoWriteUpstream() {
  if (!upstream_ || upstream_write_queue_.empty()) {
    upstream_writing_ = false;
    return;
  }
  upstream_writing_ = true;
  auto self = shared_from_this();
  upstream_->text(true);
  upstream_->async_write(net::buffer(*upstream_write_queue_.front()),
                         net::bind_executor(strand_, [self](beast::error_code ec, std::size_t) {
                           self->upstream_write_queue_.pop_front();
                           if (ec) {
                             self->RelayFail("upstream write", ec.message());
                             return;
                           }
                           self->RelayDoWriteUpstream();
                         }));
}

void WebSocketConnection::RelaySendPage(std::string frame) {
  auto self = shared_from_this();
  net::post(strand_, [self, frame = std::make_shared<const std::string>(std::move(frame))] {
    if (self->closed_) return;
    self->page_write_queue_.push_back(std::move(frame));
    if (!self->page_writing_) self->RelayDoWritePage();
  });
}

void WebSocketConnection::RelayDoWritePage() {
  if (closed_ || page_write_queue_.empty()) {
    page_writing_ = false;
    return;
  }
  page_writing_ = true;
  auto self = shared_from_this();
  ws_.text(true);
  ws_.async_write(net::buffer(*page_write_queue_.front()),
                  net::bind_executor(strand_, [self](beast::error_code ec, std::size_t) {
                    self->page_write_queue_.pop_front();
                    if (ec) {
                      self->RelayFail("page write", ec.message());
                      return;
                    }
                    self->RelayDoWritePage();
                  }));
}

void WebSocketConnection::RelayFail(const std::string& where, const std::string& message) {
  if (!relaying_) return;
  relaying_ = false;
  spdlog::warn("realtime relay {}: {}", where, message);
  if (upstream_) {
    beast::error_code ignore;
    upstream_->next_layer().close(ignore);
  }
  {
    std::lock_guard<std::mutex> lock(relay_approval_mtx_);
    relay_approval_answered_ = true;
    relay_approval_allowed_ = false;
  }
  relay_approval_cv_.notify_all();
  Finish();
}

}  // namespace pu::serve::detail
