// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/cancellation.hpp"
#include "pu/core/tool_result.hpp"
#include "tools/bash.hpp"

#include "pu/core/json.hpp"
#include "pu/core/platform.hpp"
#include "pu/core/process.hpp"
#include "tools/policy.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace pu::tools {

BashTool::BashTool(std::string sandbox_root, Pager& pager)
    : sandbox_root_(std::move(sandbox_root)), pager_(pager) {}

std::string BashTool::Name() const { return "execute_bash"; }

std::string BashTool::Description() const {
  return "Run a shell command, or read more of the last command's output.\n"
         "Omit `at` to run and read from the end; use `at='head'` for the first lines. "
         "Use `at=<line>` or `query=<text>` to read stored output without re-running the command.\n"
         "Long output is paginated; the result reports what was kept and dropped. "
         "A newer run of the same command supersedes older pages.\n"
         "The commands here run on " + pu::platform::OsName() + ". "
         "Short-lived workspace notes may be in `.pu/memory/`; list them here, then use `read_file`.\n"
         "A result carries the command's own exit code; the turn's status is a different thing. "
         "Make parallel tool calls only when they do not depend on each other.";
}

boost::json::value BashTool::ParametersSchema() const {
  return boost::json::object{
      {"type", "object"},
      {"properties",
       boost::json::object{
           {"command",
            boost::json::object{
                {"type", "string"},
                {"description", "The shell command. Not needed when reading stored output."},
            }},
           {"at",
            boost::json::object{
                {"type", "string"},
                {"description",
                 "Omit to run the command and start at its last line, or set 'head' to start at "
                 "the first. A line number reads that line of the last command's output without "
                 "running it."},
            }},
           {"query",
            boost::json::object{
                {"type", "string"},
                {"description",
                 "Find the lines of the last command's output containing this text. Reads "
                 "only; runs nothing."},
            }},
           {"context",
            boost::json::object{
                {"type", "integer"},
                {"description", "Lines shown either side of a `query` match."},
            }},
           {"limit",
            boost::json::object{
                {"type", "integer"},
                {"description", "Lines this page shows."},
            }},
       }},
  };
}

std::size_t BashTool::PageLines(const boost::json::value& args) const {
  const PagerBudget budget = pager_.budget();
  const std::size_t default_page_lines = budget.page_lines.value_or(80);
  std::size_t lines =
      json::OptionalOrDefault<std::size_t>(args, "limit").value_or(default_page_lines);
  if (lines == 0) lines = default_page_lines;
  return std::min(lines, budget.max_lines.value_or(400));
}

std::string BashTool::SourceKey(const std::string& command) const {
  std::string key = command;
  key.push_back('\x1f');
  key.append(sandbox_root_);
  return key;
}

std::string BashTool::PageResult(const Buffer& buffer, const Anchor& anchor,
                                 std::size_t lines) const {
  const Page page = Read(buffer, anchor, lines, pager_.budget().page_bytes.value_or(16384));
  const core::Verdict& verdict = buffer.verdict();
  boost::json::object extra = Envelope(buffer, page);
  return MakeToolResultJson(verdict.ok, page.text, verdict.error, verdict.exit_code, false,
                            ToolRefusal::kNone, &extra);
}

std::string BashTool::ReadAt(const Cursor& cursor, std::size_t lines) {
  auto buffer = pager_.Find(cursor.buffer);
  if (!buffer) {
    return MakeToolRefusal("that output is no longer stored. Run the command again to read it.");
  }
  if (cursor.line >= buffer->lines()) {
    return MakeToolRefusal("line " + std::to_string(cursor.line + 1) + " is past the end of the " +
                       "stored output, which has " + std::to_string(buffer->lines()) +
                       " lines.");
  }
  return PageResult(*buffer, Anchor::At(cursor), lines);
}

std::string BashTool::RunAndPage(const std::string& command, const Anchor& anchor,
                                 std::size_t lines, const pu::ToolContext& ctx,
                                 const std::string& approval_note) {
  const pu::CancellationToken stop = ctx.control != nullptr ? ctx.control->stop_token : pu::CancellationToken::None();
  const PagerBudget budget = pager_.budget();

  auto ran = core::Run(command, stop, sandbox_root_, budget.capture_bytes.value_or(262144),
                       anchor.from_end() ? core::Keep::kEnd : core::Keep::kHead);

  if (ran.verdict.stopped && !approval_note.empty()) {
    ran.verdict.error += ". The user adds: " + approval_note;
  }

  auto buffer =
      pager_.Store(std::move(ran.captured), std::move(ran.verdict), SourceKey(command));
  return PageResult(*buffer, anchor, lines);
}

std::string BashTool::SearchStoredRun(std::string_view needle, std::size_t context,
                                      std::size_t max_lines) const {
  const std::shared_ptr<const Buffer> buffer = pager_.Newest();
  if (!buffer) {
    return MakeToolRefusal("there is no stored output to search. Run a command first.");
  }

  const Matches matches = Search(*buffer, needle, context, max_lines);
  const core::Verdict& verdict = buffer->verdict();

  boost::json::object extra = Envelope(*buffer, Page{});
  extra["matches"] = boost::json::object{
      {"found", matches.count},
      {"shown", matches.shown},
      {"truncated", matches.truncated},
  };
  if (matches.count == 0) {
    return MakeToolResultJson(
        verdict.ok,
        "No line of the stored output contains '" + std::string(needle) + "'. The output that "
        "was dropped is not searchable; if the text you want may be in it, run the command "
        "again with a narrower one, such as a pipeline through grep.",
        verdict.error, verdict.exit_code, false, ToolRefusal::kNone, &extra);
  }
  return MakeToolResultJson(verdict.ok, matches.text, verdict.error, verdict.exit_code, false,
                            ToolRefusal::kNone, &extra);
}

std::string BashTool::Execute(const boost::json::value& args, pu::ToolContext& ctx) {
  const std::size_t lines = PageLines(args);

  const std::string query = json::ValueOrDefault<std::string>(args, "query", "");
  if (!query.empty()) {
    const std::size_t context =
        json::OptionalOrDefault<std::size_t>(args, "context").value_or(2);
    return SearchStoredRun(query, context, lines);
  }

  const std::string at = json::ValueOrDefault<std::string>(args, "at", "tail");
  const auto anchor = Anchor::Parse(at);
  if (!anchor) {
    return MakeToolRefusal("at must be 'head', 'tail', or a line number of the last command's "
                  "output, not '" +
                  at + "'");
  }

  if (anchor->is_cursor()) return ReadAt(anchor->cursor(), lines);

  std::string command;
  if (args.is_object() && json::HasKey(args, "command")) {
    command = boost::json::value_to<std::string>(args.at("command"));
  }
  if (command.empty()) {
    return MakeToolRefusal("'command' is required to run something. Set `at` to a line number or "
                       "`query` to search only if you meant to read the last output.");
  }

  if (ctx.security != nullptr && ctx.security->max_command_length.has_value() &&
      *ctx.security->max_command_length > 0 &&
      command.size() > *ctx.security->max_command_length) {
    return MakeToolRefusal("command exceeds maximum allowed length (" +
                  std::to_string(*ctx.security->max_command_length) + ")");
  }

  if (ctx.security != nullptr && !ctx.security->forbidden_patterns.empty() &&
      MatchesAnyPattern(command, ctx.security->forbidden_patterns)) {
    return MakeToolRefusal("Command rejected: contains a forbidden pattern. This sandbox forbids " +
                           QuoteJoin(ctx.security->forbidden_patterns) +
                           ". Rework the command to stay within them.",
                       true);
  }

  const Assessment assessment = Assess(command, ctx.security);
  if (assessment.risk == Risk::kDangerous) {
    return MakeToolRefusal("Command rejected: " + assessment.reason, true);
  }
  std::string note;
  if (assessment.risk == Risk::kApproval) {
    if (ctx.approval == nullptr || !ctx.approval->ask) {
      return MakeToolRefusal("Command needs user approval and no approval channel is open. Rework it to "
                    "avoid: " +
                        QuoteJoin(ctx.security != nullptr ? ctx.security->approval_patterns
                                                          : std::vector<std::string>{}) +
                        ".",
                    true, ToolRefusal::kNobodyToAsk);
    }
    if (!ctx.approval->ask(command, note)) {
      std::string message = "Command rejected by the user";
      if (!note.empty()) message += ". The user adds: " + note;
      return MakeToolRefusal(message, true);
    }
  }

  return RunAndPage(command, *anchor, lines, ctx, note);
}

}  // namespace pu::tools
