// SPDX-License-Identifier: GPL-3.0-only


#include "pu/core/cancel.hpp"
#include "pu/core/json.hpp"
#include "serve/serve_internal.hpp"
#include "serve/error.hpp"
#include "output_frames.hpp"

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
  for (const auto& snapshot : pending) conn->SendAsync(snapshot);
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

boost::json::object* FindBlock(boost::json::array& blocks, std::string_view id) {
  for (boost::json::value& entry : blocks) {
    if (!entry.is_object()) continue;
    boost::json::object& block = entry.as_object();
    const boost::json::value* block_id = block.if_contains("id");
    if (block_id != nullptr && block_id->is_string() &&
        boost::json::value_to<std::string>(*block_id) == id) {
      return &block;
    }
    if (auto it = block.find("children"); it != block.end() && it->value().is_array()) {
      if (boost::json::object* found = FindBlock(it->value().as_array(), id)) return found;
    }
  }
  return nullptr;
}

boost::json::object& AddBlock(boost::json::object& state, boost::json::object block) {
  boost::json::value& blocks = state["blocks"];
  if (!blocks.is_array()) blocks = boost::json::array();
  blocks.as_array().push_back(boost::json::value(std::move(block)));
  return blocks.as_array().back().as_object();
}

void FinishBlocks(boost::json::value& blocks, bool failed) {
  if (!blocks.is_array()) return;
  for (boost::json::value& entry : blocks.as_array()) {
    if (!entry.is_object()) continue;
    boost::json::object& block = entry.as_object();
    block["streaming"] = false;
    if (const boost::json::value* status = block.if_contains("status");
        status == nullptr || !status->is_string() ||
        boost::json::value_to<std::string>(*status) == "running") {
      block["status"] = failed ? "failed" : "done";
    }
    const std::string kind = json::ValueOrDefault<std::string>(block, "kind", "");
    if (auto it = block.find("children"); it != block.end()) {
      FinishBlocks(it->value(), failed);
    }
  }
}

void ApplyToState(boost::json::object& state, const std::string& type,
                  const boost::json::value* payload) {
  static const boost::json::object kNoPayload;
  const boost::json::object& body =
      (payload != nullptr && payload->is_object()) ? payload->as_object() : kNoPayload;

  if (type == "block_start") {
    const std::string id = json::ValueOrDefault<std::string>(body, "id", "");
    const std::string kind = json::ValueOrDefault<std::string>(body, "kind", "text");
    if (id.empty()) return;
    AddBlock(state, boost::json::object{{"id", id},
                                        {"kind", kind},
                                        {"text", ""},
                                        {"children", boost::json::array()},
                                        {"status", "running"},
                                        {"streaming", true},
                                        {"collapsed", false}});
    return;
  }

  if (type == "block_delta") {
    const std::string id = json::ValueOrDefault<std::string>(body, "id", "");
    const boost::json::value* add = body.if_contains("text");
    if (id.empty() || add == nullptr || !add->is_string()) return;
    boost::json::value& blocks = state["blocks"];
    if (!blocks.is_array()) blocks = boost::json::array();
    boost::json::object* block = FindBlock(blocks.as_array(), id);
    if (block == nullptr) return;
    const std::string was = json::ValueOrDefault<std::string>(*block, "text", "");
    (*block)["text"] = was + add->as_string().c_str();
    return;
  }

  if (type == "block_end") {
    const std::string id = json::ValueOrDefault<std::string>(body, "id", "");
    if (id.empty()) return;
    boost::json::value& blocks = state["blocks"];
    if (!blocks.is_array()) blocks = boost::json::array();
    boost::json::object* block = FindBlock(blocks.as_array(), id);
    if (block == nullptr) return;
    (*block)["streaming"] = false;
    (*block)["status"] = "done";
    const std::string kind = json::ValueOrDefault<std::string>(*block, "kind", "");
    if (kind == "reasoning") (*block)["collapsed"] = true;
    return;
  }

  if (type == "tool_start") {
    const std::string id = json::ValueOrDefault<std::string>(body, "id", "");
    if (id.empty()) return;
    boost::json::object tool{{"id", id},
                             {"kind", "tool"},
                             {"tool_name", json::ValueOrDefault<std::string>(body, "name", "")},
                             {"args", json::ValueOrDefault<boost::json::value>(body, "args", nullptr)},
                             {"output", ""},
                             {"error", ""},
                             {"children", boost::json::array()},
                             {"status", "running"},
                             {"streaming", false},
                             {"collapsed", false}};
    AddBlock(state, std::move(tool));
    return;
  }

  if (type == "tool_end") {
    const std::string id = json::ValueOrDefault<std::string>(body, "id", "");
    if (id.empty()) return;
    boost::json::value& blocks = state["blocks"];
    if (!blocks.is_array()) blocks = boost::json::array();
    boost::json::object* block = FindBlock(blocks.as_array(), id);
    if (block == nullptr) {
      boost::json::object tool{{"id", id},
                               {"kind", "tool"},
                               {"tool_name", json::ValueOrDefault<std::string>(body, "name", "")},
                               {"args", json::ValueOrDefault<boost::json::value>(body, "args", nullptr)},
                               {"children", boost::json::array()},
                               {"status", "done"},
                               {"streaming", false},
                               {"collapsed", true}};
      AddBlock(state, std::move(tool));
      block = FindBlock(blocks.as_array(), id);
    }
    if (block == nullptr) return;
    for (const char* key : {"output", "error", "page", "agent", "duration_ms"}) {
      if (const boost::json::value* found = body.if_contains(key)) (*block)[key] = *found;
    }
    (*block)["status"] = "done";
    (*block)["collapsed"] = true;
    return;
  }

  if (type == "done" || type == "error") {
    boost::json::value& blocks = state["blocks"];
    FinishBlocks(blocks, type == "error");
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
  if (current && !current->Closed()) current->SendTextAsync(text);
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
  // Canonical output events drive live frames in the same order they drive the
  // stored OutputBlocks. Boundaries and peer order come from the provider, not
  // from a second state machine in the server.
  std::string open_block_id;
  OutputEvent::Kind open_kind = OutputEvent::Kind::kText;
  const auto end_open = [&] {
    if (open_block_id.empty()) return;
    say({{"type", "block_end"}, {"payload", {{"id", open_block_id}}}});
    open_block_id.clear();
  };
  const auto start_open = [&](OutputEvent::Kind kind, std::string id = {}) {
    end_open();
    open_block_id = id.empty() ? session::NewMessageId() : std::move(id);
    open_kind = kind;
    OutputBlock marker;
    marker.id = open_block_id;
    marker.kind = kind == OutputEvent::Kind::kReasoning ? OutputBlock::Kind::kReasoning
                                                        : OutputBlock::Kind::kText;
    say(outputBlockStartFrame(marker));
  };
  const auto emit_delta = [&](OutputEvent::Kind kind, std::string_view text) {
    if (text.empty()) return;
    if (open_block_id.empty() || open_kind != kind) start_open(kind);
    say({{"type", "block_delta"},
         {"payload", {{"id", open_block_id}, {"text", std::string(text)}}}});
  };
  const auto emit_event = [&](const OutputEvent& event) {
    switch (event.kind) {
      case OutputEvent::Kind::kText:
        if (event.starts_block) start_open(OutputEvent::Kind::kText, event.id);
        emit_delta(OutputEvent::Kind::kText, event.text);
        break;
      case OutputEvent::Kind::kReasoning:
        if (event.starts_block) start_open(OutputEvent::Kind::kReasoning, event.id);
        emit_delta(OutputEvent::Kind::kReasoning, event.text);
        break;
      case OutputEvent::Kind::kToolStart:
        end_open();
        say(outputEventToolStartFrame(event));
        break;
      case OutputEvent::Kind::kToolEnd:
        say(outputEventToolEndFrame(event));
        break;
    }
  };

  {
    std::lock_guard<std::mutex> lock(turn_mutex_);
    cancel_token_ = std::make_shared<std::atomic<bool>>(false);
    cancel_requested_.store(false, std::memory_order_release);
  }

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
      job.text, cancel, emit_event, cancel, std::move(job.attachments));

  end_open();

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
  if (result.usage || result.timing.total_ms > 0) {
    boost::json::object usage;
    session::SessionUsageTotal total;
    if (const auto session = runtime_.DefaultSession()) {
      const std::vector<const session::MessageNode*> chain = session->Messages().Chain();
      for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (!std::holds_alternative<session::AssistantPayload>((*it)->payload)) continue;
        usage["timestamp"] = (*it)->timestamp;
        if (const auto recorded = session->Usage().For((*it)->id)) {
          usage = session::UsageLedger::ToJson(*recorded).as_object();
          usage["timestamp"] = (*it)->timestamp;
        }
        break;
      }
      total = session->Usage().Total();
    }
    usage["total"] = session::UsageLedger::ToJson(total);
    if (!result.timing.round_ms.empty() || !result.timing.tools.empty()) {
      usage["timing"] = TurnTimingToJson(result.timing);
    }
    say({{"type", "usage"}, {"payload", std::move(usage)}});
  }
  if (result.has_error) {
    const std::string& text = !result.error_message.empty() ? result.error_message : result.content;
    // The status the failure would answer with at a route, so a reader can tell an
    // upstream refusal from this build's own fault without parsing the words.
    const unsigned status =
        result.error_code ? status_for(result.error_code) : 500;
    say({{"type", "error"}, {"payload", {{"text", text}, {"status", status}}}});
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
