// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/tool_result.hpp"
#include "tools/read_file.hpp"

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace pu::tools {

namespace {

bool Within(const std::filesystem::path& root, const std::filesystem::path& target) {
  auto r = root.begin();
  auto t = target.begin();
  for (; r != root.end(); ++r, ++t) {
    if (t == target.end() || *r != *t) return false;
  }
  return true;
}

std::string MediaTypeOf(const std::filesystem::path& path) {
  std::string ext = path.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (ext == ".png") return "image/png";
  if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
  if (ext == ".gif") return "image/gif";
  if (ext == ".webp") return "image/webp";
  if (ext == ".bmp") return "image/bmp";
  if (ext == ".pdf") return "application/pdf";
  if (ext == ".txt" || ext == ".md" || ext == ".log" || ext == ".json" || ext == ".yaml" ||
      ext == ".yml" || ext == ".toml" || ext == ".ini" || ext == ".csv" || ext == ".sh" ||
      ext == ".py" || ext == ".cpp" || ext == ".hpp" || ext == ".h" || ext == ".c" ||
      ext == ".rs" || ext == ".go" || ext == ".js" || ext == ".ts" || ext == ".html" ||
      ext == ".css" || ext == ".xml") {
    return "text/plain";
  }
  return {};
}

bool LooksPictorial(const std::string& media_type) {
  return media_type.rfind("image/", 0) == 0;
}

}  // namespace

std::string ReadFileTool::Name() const { return "read_file"; }

std::string ReadFileTool::Description() const {
  return "Open a file into the conversation. A picture comes back attached to the next request "
         "so you can see it there; a text file comes back as text, one page at a time, and paging "
         "it costs no second read. The path is relative to this workspace's sandbox root, and a "
         "path that resolves outside it is refused.\n"
         "Read the end you need, not the whole file: a file you are about to edit from its "
         "head, a log or a failure from its tail with at='tail'.\n"
         "Output comes back one page at a time. Pass page.later or page.earlier back as `at` "
         "to read the next one instead of running the command again; a page is stored, and "
         "`grep` is for what you have not stored.";
}

boost::json::value ReadFileTool::ParametersSchema() const {
  return boost::json::object{
      {"type", "object"},
      {"properties",
       boost::json::object{
           {"path",
            boost::json::object{
                {"type", "string"},
                {"description", "The file to open, relative to this workspace's sandbox root."},
            }},
           {"at",
            boost::json::object{
                {"type", "string"},
                {"description",
                 "Where to start reading: 'head', 'tail', or a 1-based line number of the "
                 "stored output. Defaults to 'head'."},
            }},
           {"limit",
            boost::json::object{
                {"type", "integer"},
                {"description", "Maximum lines to return in this page."},
            }},
       }},
      {"required", boost::json::array{"path"}},
  };
}

std::string ReadFileTool::Execute(const boost::json::value& args, pu::ToolContext& ctx) {
  const std::string named = json::ValueOrDefault<std::string>(args, "path", "");
  if (named.empty()) return MakeToolRefusal("A path is required", true);

  const std::filesystem::path root = ctx.security != nullptr && !ctx.security->sandbox_root.value_or("").empty()
                                         ? std::filesystem::path(ctx.security->sandbox_root.value_or(""))
                                         : std::filesystem::current_path();
  std::error_code ec;
  const std::filesystem::path target = std::filesystem::weakly_canonical(root / named, ec);
  if (ec) return MakeToolRefusal("cannot resolve '" + named + "': " + ec.message());
  if (!Within(std::filesystem::weakly_canonical(root, ec), target) || ec) {
    return MakeToolRefusal("'" + named +
                           "' is outside this workspace's sandbox root, so it is not a file this "
                           "agent may open",
                       true);
  }

  std::ifstream file(target, std::ios::binary);
  if (!file.is_open()) return MakeToolRefusal("cannot open '" + named + "'");
  std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if (bytes.empty()) return MakeToolRefusal("'" + named + "' is empty, so there is nothing to read");

  const std::string media_type = MediaTypeOf(target);
  const std::string name = target.filename().string();

  if (LooksPictorial(media_type)) {
    const auto stored = pager_.Attach(std::move(bytes), media_type, name);
    if (stored == nullptr) {
      return MakeToolRefusal("'" + name + "' is larger than this workspace's bound for " +
                         media_type + " (" +
                         std::to_string(pager_.PayloadBound(media_type)) +
                         " bytes), so it was not opened");
    }
    boost::json::object extra{
        {"attachment",
         boost::json::object{
             {"source", stored->id()},
             {"media_type", stored->media_type()},
             {"name", stored->name()},
             {"bytes", stored->bytes()},
         }},
    };
    return MakeToolResultJson(true, "opened '" + name + "'. It is attached to the next request, "
                                    "so you can see it there",
                              "", 0, false, ToolRefusal::kNone, &extra);
  }

  if (media_type.empty() || media_type != "text/plain") {
    return MakeToolRefusal("'" + name +
                       "' is neither a picture this build can show nor a text file it can page. "
                       "Read it with execute_bash instead if you know what it is");
  }

  // Count lines correctly: every '\n' ends a line, and a final unterminated
  // line still counts as one.
  std::size_t line_count = 0;
  for (char c : bytes) {
    if (c == '\n') ++line_count;
  }
  if (!bytes.empty() && bytes.back() != '\n') ++line_count;

  core::Captured captured{.text = std::move(bytes), .extent = {}};
  captured.extent.lines = line_count;
  captured.extent.retained = captured.extent.lines;
  captured.extent.bytes = captured.text.size();
  core::Verdict verdict;
  verdict.command = "read_file " + name;
  verdict.ok = true;
  const auto stored = pager_.Store(std::move(captured), std::move(verdict));

  const PagerBudget budget = pager_.budget();
  const std::size_t default_page_lines = budget.page_lines.value_or(80);
  std::size_t lines =
      json::OptionalOrDefault<std::size_t>(args, "limit").value_or(default_page_lines);
  if (lines == 0) lines = default_page_lines;
  lines = std::min(lines, budget.max_lines.value_or(400));

  const std::string at = json::ValueOrDefault<std::string>(args, "at", "head");
  const auto anchor = Anchor::Parse(at);
  if (!anchor) {
    return MakeToolRefusal("at must be 'head', 'tail', or a line number, not '" + at + "'");
  }

  const Page page = Read(*stored, *anchor, lines, budget.page_bytes.value_or(16384));
  boost::json::object extra = Envelope(*stored, page);
  return MakeToolResultJson(true, page.text, "", 0, false, ToolRefusal::kNone, &extra);
}

}  // namespace pu::tools
