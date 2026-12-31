// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/cancellation.hpp"
#include "pu/core/tool_result.hpp"
#include "tools/ask_dir_tool.hpp"

#include "pu/core/json.hpp"
#include "pu/core/process.hpp"
#include "pu/core/text.hpp"
#include "tools/paging.hpp"


#include <algorithm>
#include <chrono>
#include <exception>
#include <memory>
#include <utility>

namespace pu::tools {

namespace {

constexpr std::chrono::milliseconds kDelegatedTurnBudget{std::chrono::minutes(10)};

std::string Listed(const std::vector<std::string>& names) { return text::Join(names); }

bool Inside(const std::filesystem::path& base, const std::filesystem::path& target) {
  auto beside = base.begin();
  auto wanted = target.begin();
  for (; beside != base.end() && wanted != target.end(); ++beside, ++wanted) {
    if (*beside != *wanted) return false;
  }
  return beside == base.end();
}

}  // namespace

namespace {

std::string targetLabel(const Delegation& request) {
  return request.dir.empty() ? request.agent : request.dir.string();
}

std::string NoDelegate(const std::string& target, const std::string& agent) {
  const std::string what = agent.empty() ? target : agent;
  return "'" + what + "' configures no agent: it has no .pu/agents.json. Write one with "
         "edit, in the shape of this workspace's own .pu/agents.json ({\"name\": "
         "\"<name>\", \"model_binding\": {\"product\": ..., \"model\": ...}}), then ask again.";
}

void Charge(pu::ToolContext& ctx, const DelegationResult& result) {
  if (ctx.spent == nullptr) return;
  ctx.spent->prompt_tokens += result.prompt_tokens;
  ctx.spent->completion_tokens += result.completion_tokens;
  ctx.spent->cached_tokens += result.cached_tokens;
  ctx.spent->turns += result.turns;
  if (result.cost) {
    if (!ctx.spent->cost) {
      ctx.spent->cost = result.cost;
    } else if (ctx.spent->cost->unit == result.cost->unit) {
      ctx.spent->cost->amount += result.cost->amount;
    } else {
      ctx.spent->cost.reset();
    }
  }
}

}  // namespace

AskDirTool::AskDirTool(std::filesystem::path root, std::vector<std::string> allowed,
                       Pager* pager, CancellationToken cancel_token)
    : root_(std::move(root)),
      allowed_(std::move(allowed)),
      pager_(pager),
      cancel_token_(std::move(cancel_token)) {}

std::string AskDirTool::Name() const { return "ask_dir"; }

std::string AskDirTool::Description() const {
  return "Ask another agent a question and get only its answer. `ask` names who answers: an "
         "agent this table configures, a directory under this one (relative), or an absolute "
         "path to a directory elsewhere. You get the conclusion and not the reading. A "
         "conclusion a tool returns -- a delegated answer, a review, a summary -- is passed "
         "on, not restated: say what you asked, what you did with it, and what is still "
         "open.\n"
         "A directory must already carry its own configuration before you ask it: write "
         "'<dir>/.pu/agents.json' with edit first, holding {\"name\": \"name\", "
         "\"model_binding\": {\"product\": ..., \"model\": ...}} (the same shape as this "
         "workspace's own .pu/agents.json). It is not created for you, and a directory "
         "without one is refused rather than answered.";
}

boost::json::value AskDirTool::ParametersSchema() const {
  std::string ask_description;
  if (allowed_.empty()) {
    ask_description =
        "A directory to ask in, relative to this one, for what it knows about its own files. "
        "That directory must already have .pu/agents.json -- write it with edit before "
        "asking; nothing creates it for you.";
  } else {
    ask_description = std::string("Who answers: one of ") + Listed(allowed_) +
                      ", a directory to ask in relative to this one, or an absolute path to "
                      "a directory elsewhere, for what it knows about its own files. That "
                      "directory must already have .pu/agents.json -- write it with edit "
                      "before asking; nothing creates it for you.";
  }

  boost::json::object properties{
      {"ask",
       boost::json::object{
           {"type", "string"},
           {"description", std::move(ask_description)}}},
      {"prompt",
       boost::json::object{
           {"type", "string"},
           {"description",
            "The whole question. The agent asked has no idea what this conversation has said, "
            "so state what it needs rather than referring to it."}}},
  };

  return boost::json::object{
      {"type", "object"},
      {"properties", std::move(properties)},
      {"required", boost::json::array{"ask", "prompt"}},
  };
}

std::string AskDirTool::Answer(const std::string& target, const std::string& prompt,
                               const DelegationResult& result, pu::ToolContext& ctx) {
  Charge(ctx, result);

  if (pager_ == nullptr) return result.answer;

  std::string key = target;
  key.push_back('\x1f');
  key.append(prompt);

  core::Verdict verdict;
  verdict.command = "ask_dir " + target;
  verdict.ok = true;

  const auto answer = pager_->Record(result.answer, std::move(verdict), std::move(key));
  boost::json::object extra{
      {"buffer",
       boost::json::object{{"id", answer->id()},
                           {"source", answer->source()},
                           {"rank", answer->rank()}}},
  };
  if (!result.agent.empty()) {
    extra["agent"] = boost::json::object{{"name", result.agent}, {"model", result.model}};
  }
  return MakeToolResultJson(true, result.answer, "", 0, false, ToolRefusal::kNone, &extra);
}

std::string AskDirTool::Execute(const boost::json::value& args, pu::ToolContext& ctx) {
  const std::string ask = json::ValueOrDefault<std::string>(args, "ask", "");
  const std::string prompt = json::ValueOrDefault<std::string>(args, "prompt", "");

  if (prompt.empty()) return MakeToolRefusal("A question is required", true);
  if (ask.empty()) return MakeToolRefusal("Name who answers: an agent or a directory", true);

  Delegation request;
  request.prompt = prompt;
  request.cancel_token = cancel_token_;
  request.timeout = kDelegatedTurnBudget;
  const auto named = std::find(allowed_.begin(), allowed_.end(), ask);
  if (named != allowed_.end()) {
    request.agent = ask;
    request.dir = root_ / ask;
    if (!ctx.delegate) return MakeToolRefusal(NoDelegate(targetLabel(request), request.agent), true);
    const DelegationResult result = ctx.delegate(request);
    if (!result.error.empty()) return MakeToolRefusal(result.error, true);
    return Answer(request.dir.string(), prompt, result, ctx);
  }

  const std::filesystem::path relative(ask);
  std::error_code ec;
  std::filesystem::path target;
  if (relative.is_absolute()) {
    // An absolute path names a workspace this one does not own. It is allowed on purpose:
    // the target's own .pu/agents.json is the boundary, not the parent's tree.
    target = std::filesystem::weakly_canonical(relative, ec);
    if (ec) {
      return MakeToolRefusal("cannot resolve the directory '" + ask + "': " + ec.message());
    }
  } else {
    target = std::filesystem::weakly_canonical(root_ / relative, ec);
    if (ec) {
      return MakeToolRefusal("cannot resolve the directory '" + ask + "': " + ec.message());
    }
    const std::filesystem::path base = std::filesystem::weakly_canonical(root_, ec);
    if (!ec && !Inside(base, target)) {
      return MakeToolRefusal("'" + ask +
                             "' is outside this directory's own tree, so it is not a directory "
                             "this agent may ask. What is reachable is a path under here, an "
                             "absolute path with its own .pu/agents.json, or an agent this "
                             "table's `delegates` names",
                         true);
    }
    if (target == base) {
      return MakeToolRefusal("'" + ask + "' is this directory; ask the question here instead", true);
    }
  }
  request.dir = target;

  if (!ctx.delegate) return MakeToolRefusal(NoDelegate(targetLabel(request), request.agent), true);
  const DelegationResult result = ctx.delegate(request);
  if (!result.error.empty()) return MakeToolRefusal(result.error, true);
  return Answer(target.string(), prompt, result, ctx);
}

}  // namespace pu::tools
