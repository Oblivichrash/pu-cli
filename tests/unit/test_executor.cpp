// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/cancel.hpp"
#include "pu/runtime/executor.hpp"

#include "pu/core/platform.hpp"
#include "pu/core/error.hpp"
#include "pu/session/message.hpp"
#include "pu/tools/tool.hpp"

#include "pu/llm/error.hpp"
#include <system_error>

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

using Catch::Approx;
#include <boost/json.hpp>

#include <atomic>
#include <functional>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace pu;

TEST_CASE("BuildStaticSystemContext includes environment info", "[executor]") {
  Executor executor;
  std::string msg = executor.BuildStaticSystemContext();

  REQUIRE(msg.find("=== Environment ===") != std::string::npos);
  REQUIRE(msg.find("OS: ") != std::string::npos);
  REQUIRE(msg.find("Kernel: ") != std::string::npos);
}

TEST_CASE("BuildStaticSystemContext includes security policy when set", "[executor]") {  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = "/tmp/sandbox";
  policy.forbidden_patterns = {"rm -rf", "sudo"};
  executor.SetSecurityPolicy(policy);

  std::string msg = executor.BuildStaticSystemContext();

  REQUIRE(msg.find("=== Security Policy ===") != std::string::npos);
  REQUIRE(msg.find("Sandbox root: /tmp/sandbox") != std::string::npos);
  REQUIRE(msg.find("Forbidden patterns: ") != std::string::npos);
  REQUIRE(msg.find("'rm -rf'") != std::string::npos);
  REQUIRE(msg.find("'sudo'") != std::string::npos);
}

TEST_CASE("BuildStaticSystemContext shows empty forbidden patterns correctly", "[executor]") {
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  std::string msg = executor.BuildStaticSystemContext();

  REQUIRE(msg.find("Forbidden patterns: (none)") != std::string::npos);
}

TEST_CASE("BuildStaticSystemContext shows no-security-policy message when unset", "[executor]") {
  Executor executor;
  std::string msg = executor.BuildStaticSystemContext();

  REQUIRE(msg.find("(no security policy set)") != std::string::npos);
}

TEST_CASE("BuildStaticSystemContext names the working directory", "[executor]") {
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = "/home/user/project";
  executor.SetSecurityPolicy(policy);

  std::string msg = executor.BuildStaticSystemContext();

  REQUIRE(msg.find("Working directory: /home/user/project") != std::string::npos);
}

TEST_CASE("BuildStaticSystemContext working directory defaults to dot", "[executor]") {
  Executor executor;
  std::string msg = executor.BuildStaticSystemContext();

  REQUIRE(msg.find("Working directory: .\n") != std::string::npos);
}

TEST_CASE("BuildStaticSystemContext includes tool use guidelines", "[executor]") {
  Executor executor;
  std::string msg = executor.BuildStaticSystemContext();

  REQUIRE(msg.find("=== Tool Use Guidelines ===") != std::string::npos);
  REQUIRE(msg.find("Plan in your reasoning") != std::string::npos);
  REQUIRE(msg.find("at='tail'") != std::string::npos);
  REQUIRE(msg.find("page.later") != std::string::npos);
  REQUIRE(msg.find("parallel tool calls") != std::string::npos);
  REQUIRE(msg.find("passed on, not restated") != std::string::npos);
}

TEST_CASE("What the environment probe found reaches the request", "[executor]") {
  Executor executor;
  const std::string context = executor.BuildStaticSystemContext();

  REQUIRE(context.find("=== Environment ===") != std::string::npos);
  REQUIRE(context.find("OS: \n") == std::string::npos);
  REQUIRE(context.find("Kernel: \n") == std::string::npos);
}

TEST_CASE("The exit code table reaches the model", "[executor]") {
  Executor executor;
  const std::string context = executor.BuildStaticSystemContext();

  REQUIRE(context.find("=== Exit Codes ===") != std::string::npos);
  for (const char* code : {"0 ok", "1 bad invocation", "2 provider refused", "3 sandbox",
                           "4 stopped by a person"}) {
    INFO(code);
    REQUIRE(context.find(code) != std::string::npos);
  }
  REQUIRE(context.find("command's own exit code") != std::string::npos);
}

TEST_CASE("The static context stays short enough to re-send every turn", "[executor]") {
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = "/home/user/project";
  executor.SetSecurityPolicy(policy);
  executor.SetAgentIdentity("review", "Reviews a diff and reports what is wrong with it");

  const std::string context = executor.BuildStaticSystemContext();
  INFO(context.size() << " bytes");
  REQUIRE(context.size() < 1300);
}

TEST_CASE("An agent's identity reaches the model", "[executor]") {
  Executor executor;
  REQUIRE(executor.BuildStaticSystemContext().find("=== Identity ===") == std::string::npos);

  executor.SetAgentIdentity("review", "Reviews a diff and reports what is wrong with it");
  const std::string context = executor.BuildStaticSystemContext();
  REQUIRE(context.find("=== Identity ===") != std::string::npos);
  REQUIRE(context.find("Agent: review") != std::string::npos);
  REQUIRE(context.find("Role: Reviews a diff") != std::string::npos);
}

TEST_CASE("The system context is rendered on configuration changes", "[executor]") {
  Executor executor;
  const std::string initial = executor.BuildStaticSystemContext();
  REQUIRE(executor.BuildStaticSystemContext() == initial);

  config::SecurityPolicy policy;
  policy.sandbox_root = "/tmp/rendered";
  executor.SetSecurityPolicy(policy);
  const std::string with_policy = executor.BuildStaticSystemContext();
  REQUIRE(with_policy.find("Sandbox root: /tmp/rendered") != std::string::npos);
  REQUIRE(executor.BuildStaticSystemContext() == with_policy);

  executor.SetAgentIdentity("review", "Reviews a diff and reports what is wrong with it");
  const std::string with_identity = executor.BuildStaticSystemContext();
  REQUIRE(with_identity.find("Agent: review") != std::string::npos);
  REQUIRE(with_identity.find("Sandbox root: /tmp/rendered") != std::string::npos);
  REQUIRE(executor.BuildStaticSystemContext() == with_identity);
}

namespace {

class MockLLM : public LLMProvider {
 public:
  explicit MockLLM(std::vector<ToolCall> calls, std::string content = "",
                   bool fire_calls_once = false)
      : calls_(std::move(calls)), content_(std::move(content)), fire_calls_once_(fire_calls_once) {}

  ChatResult Chat(const ChatRequest& /*request*/) override {
    ChatResult r;
    if (!content_.empty()) {
      r.output_blocks.push_back(
          OutputBlock{OutputBlock::Kind::kText, content_, {}, {}, {}});
    }
    for (ToolCall& call : calls_) {
      r.output_blocks.push_back(
          OutputBlock{OutputBlock::Kind::kTool, {}, {}, call, {}});
    }
    if (fire_calls_once_) calls_.clear();
    if (per_round_credit_ > 0.0) {
      TokenUsage usage;
      usage.prompt_tokens = per_round_prompt_;
      usage.total_tokens = per_round_prompt_;
      if (per_round_credit_ > 0.0) usage.cost = Cost{per_round_credit_, "credits"};
      r.usage = usage;
    }
    return r;
  }

  void ReportUsagePerRound(int prompt_tokens, double credit) {
    per_round_prompt_ = prompt_tokens;
    per_round_credit_ = credit;
  }

 private:
  std::vector<ToolCall> calls_;
  std::string content_;
  bool fire_calls_once_ = false;
  int per_round_prompt_ = 0;
  double per_round_credit_ = 0.0;
};

class OfferingLLM : public LLMProvider {
 public:
  OfferingLLM(std::string wanted, std::string content = "")
      : wanted_(std::move(wanted)), content_(std::move(content)) {}

  ChatResult Chat(const ChatRequest& request) override {
    ChatResult r;
    if (!content_.empty()) {
      r.output_blocks.push_back(
          OutputBlock{OutputBlock::Kind::kText, content_, {}, {}, {}});
    }

    offered.clear();
    bool wanted_is_offered = false;
    for (const ToolDefinition& def : request.tools) {
      offered.push_back(def.name);
      if (def.name == wanted_) wanted_is_offered = true;
    }

    if (wanted_is_offered && !asked_) {
      asked_ = true;
      ToolCall call;
      call.name = wanted_;
      call.arguments = boost::json::object{};
      r.output_blocks.push_back(
          OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(call), {}});
    }
    return r;
  }

  std::vector<std::string> offered;

 private:
  std::string wanted_;
  std::string content_;
  bool asked_ = false;
};

class FailingLLM : public LLMProvider {
 public:
  ChatResult Chat(const ChatRequest& /*request*/) override {
    throw std::system_error{pu::llm::errc::provider_refused, "HTTP error 400: maximum context length is 4096 tokens"};
  }
};

class CapturingLLM : public LLMProvider {
 public:
  ChatResult Chat(const ChatRequest& request) override {
    history_.assign(request.history.begin(), request.history.end());
    ChatResult r;
    r.output_blocks.push_back(
        OutputBlock{OutputBlock::Kind::kText, "done", {}, {}, {}});
    return r;
  }

  const std::vector<ChatMessage>& captured() const { return history_; }

 private:
  std::vector<ChatMessage> history_;
};

class StoppingLLM : public LLMProvider {
 public:
  StoppingLLM(std::string content, std::string finish_reason, std::string model = "",
              std::string reasoning = "")
      : content_(std::move(content)),
        finish_reason_(std::move(finish_reason)),
        model_(std::move(model)),
        reasoning_(std::move(reasoning)) {}

  ChatResult Chat(const ChatRequest& request) override {
    if (request.on_output && !reasoning_.empty()) {
      request.on_output(ReasoningOutputEvent(reasoning_, true));
    }
    ChatResult r;
    if (!content_.empty()) {
      r.output_blocks.push_back(
          OutputBlock{OutputBlock::Kind::kText, content_, {}, {}, {}});
    }
    r.finish_reason = finish_reason_;
    r.model = model_;
    if (!reasoning_.empty()) {
      r.output_blocks.push_back(
          OutputBlock{OutputBlock::Kind::kReasoning, reasoning_, {}, {}, {}});
    }
    return r;
  }

 private:
  std::string content_;
  std::string finish_reason_;
  std::string model_;
  std::string reasoning_;
};

class AbortingLLM : public LLMProvider {
 public:
  explicit AbortingLLM(std::string reasoning) : reasoning_(std::move(reasoning)) {}

  ChatResult Chat(const ChatRequest& request) override {
    if (request.on_output) request.on_output(TextOutputEvent("half an answer", true));
    if (request.on_output) request.on_output(ReasoningOutputEvent(reasoning_, true));
    if (request.cancel_token && request.cancel_token->load(std::memory_order_acquire)) {
      throw std::system_error(core::make_error_code(core::errc::cancelled));
    }
    return {};
  }

 private:
  std::string reasoning_;
};

class TrackingTool : public Tool {
 public:
  explicit TrackingTool(std::string name = "tracking_tool") : name_(std::move(name)) {}
  std::string Name() const override { return name_; }
  std::string Description() const override { return "records execution"; }
  boost::json::value ParametersSchema() const override {
    return boost::json::object{{"type", "object"}};
  }
  std::string Execute(const boost::json::value& /*args*/, ToolContext& /*ctx*/) override {
    ++executions;
    return R"({"success":true,"blocked":false,"output":"ran","error":"","exit_code":0})";
  }

  int executions = 0;

 private:
  std::string name_;
};

class NamedTool : public Tool {
 public:
  explicit NamedTool(std::string name) : name_(std::move(name)) {}
  std::string Name() const override { return name_; }
  std::string Description() const override { return "does nothing"; }
  boost::json::value ParametersSchema() const override {
    return boost::json::object{{"type", "object"}};
  }
  std::string Execute(const boost::json::value& /*args*/, ToolContext& /*ctx*/) override {
    ++executions;
    return R"({"success":true,"blocked":false,"output":"","error":"","exit_code":0})";
  }

  int executions = 0;

 private:
  std::string name_;
};

class TwoCallLLM : public LLMProvider {
 public:
  ChatResult Chat(const ChatRequest& request) override {
    if (asked_) {
      second_round_.assign(request.history.begin(), request.history.end());
      ChatResult r;
      r.output_blocks.push_back(
          OutputBlock{OutputBlock::Kind::kText, "done", {}, {}, {}});
      return r;
    }
    asked_ = true;
    ChatResult r;
    ToolCall first;
    first.id = "call_1";
    first.name = "noting_tool";
    first.arguments = boost::json::object{};
    ToolCall second;
    second.id = "call_2";
    second.name = "noting_tool";
    second.arguments = boost::json::object{};
    r.output_blocks.push_back(
        OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(first), {}});
    r.output_blocks.push_back(
        OutputBlock{OutputBlock::Kind::kTool, {}, {}, std::move(second), {}});
    return r;
  }

  const std::vector<ChatMessage>& second_round() const { return second_round_; }

 private:
  bool asked_ = false;
  std::vector<ChatMessage> second_round_;
};

}  // namespace

TEST_CASE("Executor fires tool_start/tool_end callbacks around tool execution",
          "[executor][tool_loop][output_events]") {
  Toolbox toolbox;
  auto tracking = std::make_unique<TrackingTool>();
  auto* tracking_ptr = tracking.get();
  toolbox.RegisterTool(std::move(tracking));

  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  ToolCall call;
  call.id = "";  // let Executor assign a generated id
  call.name = "tracking_tool";
  call.arguments = boost::json::value{{"flag", true}};

  MockLLM mock(std::vector<ToolCall>{call}, "done", /*fire_calls_once=*/true);

  std::vector<std::string> started_ids;
  std::vector<std::string> started_names;
  std::vector<boost::json::value> started_args;
  std::vector<std::string> ended_ids;
  std::vector<std::string> ended_names;
  std::vector<boost::json::value> ended_args;
  std::vector<std::string> ended_outputs;
  std::vector<std::string> ended_errors;
  std::vector<boost::json::value> ended_pages;
  std::vector<std::int64_t> ended_durations_ms;

  OutputCallback output = [&](const OutputEvent& event) {
    if (event.kind == OutputEvent::Kind::kToolStart) {
      started_ids.push_back(event.tool.id);
      started_names.push_back(event.tool.name);
      started_args.push_back(event.tool.arguments);
    } else if (event.kind == OutputEvent::Kind::kToolEnd) {
      ended_ids.push_back(event.tool_id);
      ended_names.push_back(event.tool_name);
      ended_args.push_back(event.arguments);
      ended_outputs.push_back(event.output);
      ended_errors.push_back(event.error);
      ended_pages.push_back(event.page);
      ended_durations_ms.push_back(event.duration_ms);
    }
  };

  Conversation ws;
  ExecutionResult result = executor.Execute("run it", ws,
                                            {.provider = &mock,
                                             .toolbox = &toolbox,
                                             .output_callback = output});

  REQUIRE(result.has_error == false);
  REQUIRE(result.content == "done");
  REQUIRE(result.timing.total_ms >= 0);
  REQUIRE(result.timing.round_ms.size() == static_cast<std::size_t>(result.rounds));
  REQUIRE(result.timing.tools.size() == 1);
  REQUIRE(tracking_ptr->executions == 1);

  REQUIRE(started_ids.size() == 1);
  REQUIRE(ended_ids.size() == 1);

  REQUIRE_FALSE(started_ids[0].empty());
  REQUIRE(started_ids[0] == ended_ids[0]);

  REQUIRE(started_names[0] == "tracking_tool");
  REQUIRE(started_args[0].is_object());
  REQUIRE(started_args[0].as_object().at("flag") == true);

  REQUIRE(ended_names[0] == "tracking_tool");
  REQUIRE(ended_args[0].is_object());
  REQUIRE(ended_args[0].as_object().at("flag") == true);

  REQUIRE(ended_outputs[0] == "ran");
  REQUIRE(ended_errors[0].empty());
  REQUIRE(ended_pages[0].is_null());
  REQUIRE(ended_durations_ms.size() == 1);
  REQUIRE(ended_durations_ms[0] >= 0);

  bool found_paired_tool_msg = false;
  for (const auto& msg : ws.History()) {
    if (msg.role == "tool" && msg.tool_call_id == started_ids[0]) {
      found_paired_tool_msg = true;
      break;
    }
  }
  REQUIRE(found_paired_tool_msg);
}

TEST_CASE("A turn's usage sums what every round of the tool loop reported", "[executor][tool_loop][usage]") {
  Toolbox toolbox;
  auto tracking = std::make_unique<TrackingTool>();
  toolbox.RegisterTool(std::move(tracking));

  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  ToolCall call;
  call.name = "tracking_tool";
  call.arguments = boost::json::value{{"flag", true}};

  MockLLM mock(std::vector<ToolCall>{call}, "done", /*fire_calls_once=*/true);
  mock.ReportUsagePerRound(/*prompt_tokens=*/100, /*credit=*/0.05);

  Conversation ws;
  ExecutionResult result = executor.Execute("run it", ws, {.provider = &mock, .toolbox = &toolbox});

  REQUIRE(result.has_error == false);
  REQUIRE(result.content == "done");
  REQUIRE(result.usage.has_value());
  REQUIRE(result.usage->prompt_tokens == 200);
  REQUIRE(result.usage->cost.has_value());
  REQUIRE(result.usage->cost->amount == Approx(0.10));
  REQUIRE(result.usage->cost->unit == "credits");
}

TEST_CASE("Rebuilding the registry leaves one address the executor can keep reading",
          "[executor][tool_loop]") {
  Toolbox toolbox;
  toolbox.RegisterTool(std::make_unique<NamedTool>("older_tool"));
  const Toolbox* address = &toolbox;

  toolbox.Clear();
  toolbox.RegisterTool(std::make_unique<NamedTool>("newer_tool"));

  REQUIRE(&toolbox == address);
  const auto defs = toolbox.ToolDefinitions();
  REQUIRE(defs.size() == 1);
  REQUIRE(defs.front().name == "newer_tool");
}

TEST_CASE("A registry rejects a tool without a name instead of throwing", "[executor][tool_loop]") {
  Toolbox toolbox;
  REQUIRE(toolbox.RegisterTool(nullptr) == false);
  REQUIRE(toolbox.RegisterTool(std::make_unique<NamedTool>("")) == false);
  REQUIRE(toolbox.ToolDefinitions().empty());
}

TEST_CASE("A rejected registration leaves the registry usable", "[executor][tool_loop]") {
  Toolbox toolbox;
  REQUIRE(toolbox.RegisterTool(std::make_unique<NamedTool>("keeper")) == true);
  REQUIRE(toolbox.RegisterTool(std::make_unique<NamedTool>("")) == false);
  REQUIRE(toolbox.RegisterTool(std::make_unique<NamedTool>("later")) == true);

  const auto defs = toolbox.ToolDefinitions();
  REQUIRE(defs.size() == 2);
}

TEST_CASE("A tool the registry no longer holds cannot be executed", "[executor][tool_loop]") {
  Toolbox toolbox;
  toolbox.RegisterTool(std::make_unique<NamedTool>("older_tool"));
  toolbox.Clear();

  ToolContext ctx;
  const std::string raw = toolbox.ExecuteTool("older_tool", boost::json::object{}, ctx);
  const tools::ToolResult parsed = tools::ParseToolResult(raw);

  REQUIRE(parsed.valid);
  REQUIRE(parsed.success == false);
  REQUIRE(parsed.error == "Tool not found: older_tool");
}

TEST_CASE("The executor sends the system inputs ahead of the stored turns", "[executor][request]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);
  executor.SetSystemPrompt("be brief");

  Conversation ws;

  CapturingLLM provider;
  ExecutionResult result = executor.Execute("hello", ws, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.has_error == false);

  const std::vector<ChatMessage>& sent = provider.captured();
  REQUIRE(sent.size() == 2);

  REQUIRE(sent[0].role == "system");
  REQUIRE(sent[0].Text().find("be brief") == 0);
  REQUIRE(sent[0].Text().find("=== Environment ===") != std::string::npos);

  REQUIRE(sent[1].role == "user");
  REQUIRE(sent[1].Text() == "hello");
}

TEST_CASE("The executor sends no prompt of its own", "[executor][request]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  Conversation ws;

  CapturingLLM provider;
  executor.Execute("hello", ws, {.provider = &provider, .toolbox = &toolbox});

  const std::vector<ChatMessage>& sent = provider.captured();
  REQUIRE(sent.size() == 2);
  REQUIRE(sent[0].Text().find("=== Environment ===") == 0);
}

TEST_CASE("A failed request is reported and not stored", "[executor][errors]") {
  const bool was_set = platform::ShutdownRequested();
  platform::ShutdownToken()->store(false, std::memory_order_release);

  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  Conversation ws;
  FailingLLM provider;
  const ExecutionResult result = executor.Execute("hello", ws, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.has_error);
  REQUIRE(result.error_message.find("maximum context length") != std::string::npos);

  const std::vector<ChatMessage> history = ws.History();
  REQUIRE(history.size() == 1);
  REQUIRE(history[0].role == "user");
  REQUIRE(history[0].Text() == "hello");

  platform::ShutdownToken()->store(was_set, std::memory_order_release);
}

TEST_CASE("A stop the caller asked for is not reported as a failure", "[executor][tool_loop]") {
  platform::ShutdownToken()->store(false, std::memory_order_release);

  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  FailingLLM provider;
  const CancelToken withdrawn = std::make_shared<std::atomic<bool>>(true);

  Conversation ws;
  const ExecutionResult result = executor.Execute(
      "ask", ws, {.provider = &provider, .toolbox = &toolbox, .cancel_token = withdrawn});

  REQUIRE(result.has_error == false);
  REQUIRE(result.content.empty());

  REQUIRE(ws.History().size() == 1);
  REQUIRE(ws.History()[0].role == "user");
}

TEST_CASE("A turn nobody watches live prints its thinking beside the answer",
          "[executor][stream]") {
  const bool was_set = platform::ShutdownRequested();
  platform::ShutdownToken()->store(false, std::memory_order_release);

  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  StoppingLLM provider("pong", "stop", "", "the user wants one word");
  Conversation ws;

  std::ostringstream thinking;
  std::streambuf* carried = std::cerr.rdbuf(thinking.rdbuf());
  const ExecutionResult result =
      executor.Execute("hello", ws, {.provider = &provider, .toolbox = &toolbox});
  std::cerr.rdbuf(carried);

  REQUIRE(result.content == "pong");
  // The thinking went to stderr, under a line of its own; stdout keeps the reply alone.
  REQUIRE(thinking.str().find("\nthinking:\n") != std::string::npos);
  REQUIRE(thinking.str().find("the user wants one word") != std::string::npos);

  platform::ShutdownToken()->store(was_set, std::memory_order_release);
}

TEST_CASE("A cancelled round keeps the reasoning already streamed", "[executor][tool_loop]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  AbortingLLM provider("half a thought");
  const CancelToken withdrawn = std::make_shared<std::atomic<bool>>(true);

  Conversation ws;
  const ExecutionResult result = executor.Execute(
      "ask", ws, {.provider = &provider, .toolbox = &toolbox, .cancel_token = withdrawn});

  REQUIRE_FALSE(result.has_error);
  REQUIRE(result.content == "half an answer");
  REQUIRE(ws.History().size() == 2);
  const std::vector<OutputBlock> blocks = ws.History()[1].output_blocks;
  REQUIRE(blocks.size() == 2);
  REQUIRE(blocks[0].kind == OutputBlock::Kind::kText);
  REQUIRE(blocks[0].text == "half an answer");
  REQUIRE(blocks[1].kind == OutputBlock::Kind::kReasoning);
  REQUIRE(blocks[1].text == "half a thought");
  const std::vector<const OutputBlock*> reasoning = ReasoningOutputBlocks(blocks);
  REQUIRE(reasoning.size() == 1);
  REQUIRE(reasoning[0]->text == "half a thought");
}

TEST_CASE("A shutdown abandons the turn without calling it a cancel", "[executor][tool_loop]") {
  platform::ShutdownToken()->store(false, std::memory_order_release);

  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  FailingLLM provider;

  Conversation ws;
  platform::ShutdownToken()->store(true, std::memory_order_release);
  struct Reset {
    ~Reset() { platform::ShutdownToken()->store(false, std::memory_order_release); }
  } reset;
  (void)reset;

  const ExecutionResult result = executor.Execute("ask", ws, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.has_error == false);
  REQUIRE(result.outcome == TurnOutcome::kCompleted);
  REQUIRE(ws.History().size() == 1);
  REQUIRE(ws.History()[0].role == "user");
}

TEST_CASE("A reply stopped at the token limit is reported as incomplete", "[executor][tool_loop]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  StoppingLLM provider("half a sentence", "length");
  Conversation ws;
  const ExecutionResult result = executor.Execute("write a lot", ws, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.has_error == false);
  REQUIRE(result.content == "half a sentence");
  REQUIRE_FALSE(result.notice.empty());
  REQUIRE(ws.History().size() == 2);
}

TEST_CASE("A reply the model ended itself carries no remark", "[executor][tool_loop]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  StoppingLLM provider("a whole answer", "stop");
  Conversation ws;
  const ExecutionResult result = executor.Execute("ask", ws, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.has_error == false);
  REQUIRE(result.content == "a whole answer");
  REQUIRE(result.notice.empty());
}

TEST_CASE("A tool call without a name still gets an answer in the store", "[executor][tool_loop]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  ToolCall call;
  call.id = "call_1";
  call.name = "";  // the provider named no tool
  call.arguments = boost::json::object{};

  MockLLM provider(std::vector<ToolCall>{call}, "done", /*fire_calls_once=*/true);

  Conversation ws;
  const ExecutionResult result = executor.Execute("go", ws, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.has_error == false);

  bool stored_call = false;
  bool stored_answer = false;
  for (const auto& msg : ws.History()) {
    if (msg.role == "assistant" && pu::HasToolCalls(msg.output_blocks)) {
      for (const auto& tc : pu::ProjectToolCallsJson(msg.output_blocks)) {
        if (tc.at("id") == "call_1") stored_call = true;
      }
    }
    if (msg.role == "tool" && msg.tool_call_id == "call_1") stored_answer = true;
  }
  REQUIRE(stored_call);
  REQUIRE(stored_answer);
}

TEST_CASE("The model that answered is carried out of the turn", "[executor][tool_loop]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  StoppingLLM provider("hi", "stop", "gpt-4o-mini-2024-07-18");
  Conversation ws;
  const ExecutionResult result = executor.Execute("ask", ws, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.model == "gpt-4o-mini-2024-07-18");
}

TEST_CASE("Reasoning reaches the caller as it is produced", "[executor][tool_loop]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  StoppingLLM provider("answer", "stop", "", "weighing the options");
  std::string streamed;
  Conversation ws;
  const ExecutionResult result = executor.Execute(
      "think", ws,
      {.provider = &provider,
       .toolbox = &toolbox,
       .output_callback = [&](const OutputEvent& event) {
         if (event.kind == OutputEvent::Kind::kReasoning) streamed += event.text;
       }});

  REQUIRE(streamed == "weighing the options");
  REQUIRE(result.content == "answer");
}

// A mid-turn user message would split the stored assistant turn on replay:
// the page treats every user message as a new turn, so anything said between
// the tool calls would appear after the reasoning once the page reloads.
// Keep the turn contiguous: user, assistant, tools, assistant.
TEST_CASE("A tool round keeps one user message and one reply",
          "[executor][tool_loop][replay]") {
  Toolbox toolbox;
  Executor executor;
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  executor.SetSecurityPolicy(policy);

  auto noting = std::make_unique<TrackingTool>("noting_tool");
  toolbox.RegisterTool(std::move(noting));

  TwoCallLLM provider;
  Conversation ws;
  const CancelToken live = std::make_shared<std::atomic<bool>>(false);
  const ExecutionResult result =
      executor.Execute("go", ws, {.provider = &provider, .toolbox = &toolbox, .cancel_token = live});

  REQUIRE(result.has_error == false);
  REQUIRE(result.content == "done");

  const std::vector<ChatMessage>& messages = provider.second_round();
  REQUIRE(messages.size() == 5);
  REQUIRE(messages[0].role == "system");
  REQUIRE(messages[1].role == "user");
  REQUIRE(messages[2].role == "assistant");
  REQUIRE(pu::HasToolCalls(messages[2].output_blocks));
  REQUIRE(messages[3].role == "tool");
  REQUIRE(messages[3].tool_call_id == "call_1");
  REQUIRE(messages[4].role == "tool");
  REQUIRE(messages[4].tool_call_id == "call_2");
  // The old code appended a user note after the receipts; it is gone.
  for (const ChatMessage& msg : messages) {
    REQUIRE(msg.Text().find("stopped: wrong file") == std::string::npos);
  }

  const std::vector<ChatMessage> stored = ws.History();
  REQUIRE(stored.size() == 5);
  REQUIRE(stored[0].role == "user");
  REQUIRE(stored[1].role == "assistant");
  REQUIRE(stored[2].role == "tool");
  REQUIRE(stored[3].role == "tool");
  REQUIRE(stored[4].role == "assistant");
  REQUIRE(stored[4].Text() == "done");
}

class RefusingTool : public Tool {
 public:
  explicit RefusingTool(tools::Refusal refusal) : refusal_(refusal) {}

  std::string Name() const override { return "execute_bash"; }
  std::string Description() const override { return "refuses what the policy names"; }
  boost::json::value ParametersSchema() const override {
    return boost::json::object{{"type", "object"}};
  }
  std::string Execute(const boost::json::value& /*args*/, ToolContext& /*ctx*/) override {
    return tools::MakeToolResultJson(false, "", "refused before it ran", -1, true, refusal_);
  }

 private:
  tools::Refusal refusal_;
};

namespace {

std::vector<ToolCall> OneCallTo(const std::string& name) {
  ToolCall call;
  call.id = "call_1";
  call.name = name;
  call.arguments = boost::json::object{{"command", "sudo rm -rf /"}};
  return {call};
}

}  // namespace

TEST_CASE("A turn every one of whose calls the sandbox refused says so", "[executor][refusal]") {
  Executor executor;
  Conversation conversation;
  MockLLM provider(OneCallTo("execute_bash"), /*content=*/"", /*fire_calls_once=*/true);
  Toolbox toolbox;
  toolbox.RegisterTool(std::make_unique<RefusingTool>(tools::Refusal::kPolicy));

  const ExecutionResult result =
      executor.Execute("try it", conversation, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.blocked_tool_calls == 1);
  REQUIRE(result.unaskable_tool_calls == 0);
  REQUIRE(result.only_blocked_calls);
  REQUIRE_FALSE(result.only_unaskable_calls);
  REQUIRE(result.has_error);
}

TEST_CASE("A turn refused only for want of an approval channel is a different answer",
          "[executor][refusal]") {
  Executor executor;
  Conversation conversation;
  MockLLM provider(OneCallTo("execute_bash"), "", true);
  Toolbox toolbox;
  toolbox.RegisterTool(std::make_unique<RefusingTool>(tools::Refusal::kNobodyToAsk));

  const ExecutionResult result =
      executor.Execute("try it", conversation, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.blocked_tool_calls == 1);
  REQUIRE(result.unaskable_tool_calls == 1);
  REQUIRE(result.only_blocked_calls);
  REQUIRE(result.only_unaskable_calls);
  REQUIRE(result.error_message.find("nothing here can ask") != std::string::npos);
}

TEST_CASE("A refusal the turn recovered from is not the turn's outcome",
          "[executor][refusal]") {
  Executor executor;
  Conversation conversation;
  MockLLM provider(OneCallTo("execute_bash"), "answered anyway", /*fire_calls_once=*/true);
  Toolbox toolbox;
  toolbox.RegisterTool(std::make_unique<RefusingTool>(tools::Refusal::kPolicy));

  const ExecutionResult result =
      executor.Execute("try it", conversation, {.provider = &provider, .toolbox = &toolbox});

  REQUIRE(result.blocked_tool_calls == 1);
  REQUIRE_FALSE(result.only_blocked_calls);
  REQUIRE_FALSE(result.has_error);
  REQUIRE(result.content == "answered anyway");
}
