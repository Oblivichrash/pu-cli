// SPDX-License-Identifier: GPL-3.0-only


#include "pu/core/cancel.hpp"
#include "serve/serve_internal.hpp"

#include <boost/json.hpp>
#include <spdlog/spdlog.h>

#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "pu/core/text.hpp"
#include "pu/runtime/runtime.hpp"

namespace pu::serve::detail {

SessionRunner::SessionRunner(Runtime& runtime) : runtime_(runtime) {
  worker_ = std::thread([this] { WorkerMain(); });
}

SessionRunner::~SessionRunner() { Stop(); }

bool SessionRunner::Attach(const std::shared_ptr<WebSocketConnection>& conn) {
  std::shared_ptr<WebSocketConnection> replaced;
  std::deque<boost::json::object> pending;
  {
    std::lock_guard<std::mutex> lock(attach_mutex_);
    auto current = attached_.lock();
    if (current && current != conn && !current->Closed() && current->AttachedToPage()) {
      if (conn->ClientId().empty() || conn->ClientId() != current->ClientId()) return false;
      spdlog::info("Replacing this page's earlier socket");
      replaced = current;
    }
    if (current && current != conn) current->DetachFromPage();
    attached_ = conn;
    pending = SnapshotsForNextPage();
  }
  if (replaced) replaced->Close();
  for (const auto& snapshot : pending) conn->Send(snapshot);
  return true;
}

void SessionRunner::Detach(const std::shared_ptr<WebSocketConnection>& conn) {
  bool left_alone = false;
  {
    std::lock_guard<std::mutex> lock(attach_mutex_);
    if (auto current = attached_.lock(); current == conn) {
      attached_.reset();
      left_alone = true;
    }
  }
  if (left_alone) RequestCancel(false);
}

std::shared_ptr<SessionRunner::TurnRecord> SessionRunner::RecordOf(
    const std::string& turn_id) const {
  std::lock_guard<std::mutex> lock(turns_mutex_);
  for (auto it = turns_.rbegin(); it != turns_.rend(); ++it) {
    if ((*it)->id == turn_id) return *it;
  }
  return nullptr;
}

namespace {

void ApplyToState(boost::json::object& state, const std::string& type,
                  const boost::json::value* payload) {
  static const boost::json::object kNoPayload;
  const boost::json::object& body =
      (payload != nullptr && payload->is_object()) ? payload->as_object() : kNoPayload;

  if (type == "chunk" || type == "thinking") {
    const boost::json::value* add = body.if_contains("text");
    if (add == nullptr || !add->is_string()) return;
    const char* field = type == "chunk" ? "text" : "thinking";
    std::string merged;
    if (const boost::json::value* was = state.if_contains(field);
        was != nullptr && was->is_string()) {
      merged = was->as_string().c_str();
    }
    merged.append(add->as_string().c_str());
    state[field] = std::move(merged);
    return;
  }

  if (type == "tool_start") {
    boost::json::value& tools = state["tools"];
    if (!tools.is_array()) tools = boost::json::array();
    tools.as_array().push_back(boost::json::object{{"id", body.at("id")},
                                                   {"name", body.at("name")},
                                                   {"args", body.at("args")},
                                                   {"state", "running"}});
    return;
  }

  if (type == "tool_end") {
    boost::json::value& tools = state["tools"];
    if (tools.is_array()) {
      for (auto& entry : tools.as_array()) {
        if (!entry.is_object() || entry.as_object().at("id") != body.at("id")) continue;
        boost::json::object& tool = entry.as_object();
        tool["state"] = "done";
        for (const char* key : {"output", "error", "page"}) {
          if (const boost::json::value* found = body.if_contains(key)) tool[key] = *found;
        }
        return;
      }
    }
    boost::json::value& created = state["tools"];
    if (!created.is_array()) created = boost::json::array();
    created.as_array().push_back(boost::json::value(body));
    return;
  }

  if (payload != nullptr) state[type] = *payload;
  if (type == "done") state["finished"] = true;
}

}  // namespace

void SessionRunner::AppendFrame(boost::json::value frame) {
  const boost::json::object& msg = frame.as_object();
  const std::string type(msg.at("type").as_string().c_str());
  const boost::json::value* payload = msg.if_contains("payload");
  {
    std::lock_guard<std::mutex> lock(frame_mutex_);
    if (!turns_.empty()) ApplyToState(turns_.back()->state, type, payload);
  }
  std::string protocol = boost::json::serialize(frame);
  if (!text::IsValidUtf8(protocol)) protocol = text::SanitizeUtf8(protocol);
  auto text = std::make_shared<const std::string>(std::move(protocol));
  std::shared_ptr<WebSocketConnection> current;
  {
    std::lock_guard<std::mutex> lock(attach_mutex_);
    current = attached_.lock();
  }
  if (current && !current->Closed()) current->SendText(text);
}

void SessionRunner::FinishTurn() {
  std::lock_guard<std::mutex> lock(frame_mutex_);
  if (turns_.empty()) return;
  turns_.back()->finished = true;
  turns_.back()->state["finished"] = true;
}

void SessionRunner::Submit(std::string text, std::vector<Attachment> attachments,
                           std::shared_ptr<WebSocketConnection> conn) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    Job job;
    job.text = std::move(text);
    job.attachments = std::move(attachments);
    job.conn = std::move(conn);
    job.turn_id = session::NewMessageId();
    jobs_.push_back(std::move(job));
  }
  cv_.notify_one();
}

void SessionRunner::Stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return;
    stopping_ = true;
    jobs_.clear();
  }
  {
    std::lock_guard<std::mutex> lock(turn_mutex_);
    if (cancel_token_) cancel_token_->store(true);
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
}

SessionRunner::Tokens SessionRunner::CurrentTokens() const {
  std::lock_guard<std::mutex> lock(turn_mutex_);
  return Tokens{cancel_token_};
}

void SessionRunner::CancelTurn() { RequestCancel(true); }

void SessionRunner::RequestCancel(bool by_page) {
  std::lock_guard<std::mutex> lock(turn_mutex_);
  if (!cancel_token_) return;
  if (by_page) cancel_requested_.store(true, std::memory_order_release);
  cancel_token_->store(true);
}

void SessionRunner::WorkerMain() {
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
      if (stopping_ && jobs_.empty()) return;
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    try {
      RunJob(job);
    } catch (const std::exception& e) {
      spdlog::error("turn failed: {}", e.what());
      ReportFailedTurn(job, e.what());
    }
  }
}

void SessionRunner::ReportFailedTurn(const Job& /*job*/, const std::string& reason) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
  }
  try {
    AppendFrame({{"type", "error"}, {"payload", {{"text", reason}}}});
    AppendFrame({{"type", "done"}, {"payload", boost::json::object{}}});
    FinishTurn();
  } catch (const std::exception& e) {
    spdlog::error("could not report a failed turn: {}", e.what());
  }
}

void SessionRunner::RunJob(Job& job) {
  {
    std::lock_guard<std::mutex> lock(turns_mutex_);
    auto record = std::make_shared<TurnRecord>();
    record->id = job.turn_id;
    turns_.push_back(std::move(record));
    while (turns_.size() > kTurnsKept) turns_.pop_front();
  }

  if (!job.conn) {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = true;
  }

  const auto say = [&](boost::json::value frame) { AppendFrame(std::move(frame)); };

  {
    std::lock_guard<std::mutex> lock(turn_mutex_);
    cancel_token_ = std::make_shared<std::atomic<bool>>(false);
    cancel_requested_.store(false, std::memory_order_release);
  }

  ToolCallbacks tool_cb;
  tool_cb.on_start = [&](const std::string& id, const std::string& name,
                         const boost::json::value& args) {
    say({{"type", "tool_start"}, {"payload", {{"id", id}, {"name", name}, {"args", args}}}});
  };
  tool_cb.on_end = [&](const std::string& id, const std::string& name,
                       const boost::json::value& args, const std::string& output,
                       const std::string& error, const boost::json::value& page) {
    boost::json::object payload{
        {"id", id}, {"name", name}, {"args", args}, {"output", output}, {"error", error}};
    if (!page.is_null()) payload["page"] = page;
    say({{"type", "tool_end"}, {"payload", std::move(payload)}});
  };

  runtime_.EnableApprovalGate();
  runtime_.SetOnApprovalAsk([&](const std::string& command) {
    say({{"type", "approval_ask"}, {"payload", {{"command", command}}}});
  });

  CancelToken cancel;
  {
    std::lock_guard<std::mutex> lock(turn_mutex_);
    cancel = cancel_token_;
  }

  ExecutionResult result = runtime_.ProcessInput(
      job.text, cancel,
      [&](std::string_view chunk) {
        if (chunk.empty()) return;
        say({{"type", "chunk"},
             {"payload", {{"text", std::string(chunk)}, {"turn_id", job.turn_id}}}});
      },
      tool_cb,
      [&](std::string_view thought) {
        if (thought.empty()) return;
        say({{"type", "thinking"},
             {"payload", {{"text", std::string(thought)}, {"turn_id", job.turn_id}}}});
      },
      cancel, std::move(job.attachments));

  const bool page_asked = cancel_requested_.exchange(false, std::memory_order_acq_rel);
  {
    std::lock_guard<std::mutex> lock(turn_mutex_);
    cancel_token_.reset();
  }

  if (cancel && cancel->load(std::memory_order_acquire)) {
    const bool page_is_here = job.conn && job.conn->AttachedToPage();
    if (!page_asked || !page_is_here) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
      }
      FinishTurn();
      return;
    }
  }

  if (!result.notice.empty()) {
    say({{"type", "notice"}, {"payload", {{"text", result.notice}}}});
  }
  if (result.usage) {
    boost::json::object usage;
    session::SessionUsageTotal total;
    if (const auto session = runtime_.DefaultSession()) {
      const std::vector<const session::MessageNode*> chain = session->Messages().Chain();
      for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (!std::holds_alternative<session::AssistantPayload>((*it)->payload)) continue;
        if (const auto recorded = session->Usage().For((*it)->id)) {
          usage = session::UsageLedger::ToJson(*recorded).as_object();
        }
        break;
      }
      total = session->Usage().Total();
    }
    usage["total"] = session::UsageLedger::ToJson(total);
    say({{"type", "usage"}, {"payload", std::move(usage)}});
  }
  if (result.has_error) {
    const std::string& text = !result.error_message.empty() ? result.error_message : result.content;
    say({{"type", "error"}, {"payload", {{"text", text}}}});
  } else if (result.model.empty()) {
    say({{"type", "done"}});
  } else {
    say({{"type", "done"}, {"payload", {{"model", result.model}}}});
  }

  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
  }
  FinishTurn();
}

std::deque<boost::json::object> SessionRunner::SnapshotsForNextPage() const {
  std::deque<boost::json::object> snapshots;
  std::lock_guard<std::mutex> list_lock(turns_mutex_);
  std::lock_guard<std::mutex> state_lock(frame_mutex_);
  if (turns_.empty()) return snapshots;
  const std::size_t from = turns_.size() >= 2 ? turns_.size() - 2 : 0;
  for (std::size_t i = from; i < turns_.size(); ++i) {
    const TurnRecord& record = *turns_[i];
    boost::json::object payload = record.state;
    payload["finished"] = record.finished;
    payload["turn_id"] = record.id;
    snapshots.push_back(
        boost::json::object{{"type", "turn_snapshot"}, {"payload", std::move(payload)}});
  }
  return snapshots;
}

}  // namespace pu::serve::detail
