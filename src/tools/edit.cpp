// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/tool_result.hpp"
#include "tools/edit.hpp"

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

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

struct MatchLocation {
  int line = 0;
  int column = 0;
};

std::vector<std::size_t> FindAllOccurrences(const std::string& content,
                                            const std::string& old_text) {
  std::vector<std::size_t> positions;
  if (old_text.empty()) return positions;
  std::size_t pos = 0;
  while ((pos = content.find(old_text, pos)) != std::string::npos) {
    positions.push_back(pos);
    pos += old_text.size();
  }
  return positions;
}

MatchLocation OffsetToLineColumn(const std::string& content, std::size_t offset) {
  MatchLocation loc;
  loc.line = 1;
  loc.column = 1;
  for (std::size_t i = 0; i < offset && i < content.size(); ++i) {
    if (content[i] == '\n') {
      ++loc.line;
      loc.column = 1;
    } else {
      ++loc.column;
    }
  }
  return loc;
}

}  // namespace

std::string EditTool::Name() const { return "edit"; }

std::string EditTool::Description() const {
  return "Precise text replacement, and file creation when `old` is empty. With `old` set, "
         "replaces occurrences of `old` with `new` in the file at `path`. With `old` empty, "
         "creates (or overwrites) the file at `path` with the content of `new`. The path is "
         "relative to this workspace's sandbox root (dot-directories such as `.pu/` are "
         "ordinary paths), and a path that resolves outside it is refused. Returns the "
         "operation performed, the number of occurrences replaced, and the line/column of "
         "each match so the caller can verify where the change landed.";
}

boost::json::value EditTool::ParametersSchema() const {
  return boost::json::object{
      {"type", "object"},
      {"properties",
       boost::json::object{
           {"path",
            boost::json::object{
                {"type", "string"},
                {"description", "File path (relative to sandbox root)"},
            }},
           {"old",
            boost::json::object{
                {"type", "string"},
                {"description", "Exact text to replace. Empty to create or overwrite the file "
                                "with `new`."},
            }},
           {"new",
            boost::json::object{
                {"type", "string"},
                {"description", "Replacement text, or file content when `old` is empty"},
            }},
           {"replace_all",
            boost::json::object{
                {"type", "boolean"},
                {"description",
                 "When true, replace every occurrence of `old`. When false (default), replace "
                 "only the first occurrence."},
            }},
       }},
      {"required", boost::json::array{"path", "old", "new"}},
  };
}

std::string EditTool::Execute(const boost::json::value& args, pu::ToolContext& ctx) {
  const std::string path = json::ValueOrDefault<std::string>(args, "path", "");
  const std::string old_text = json::ValueOrDefault<std::string>(args, "old", "");
  const std::string new_text = json::ValueOrDefault<std::string>(args, "new", "");
  const bool replace_all = json::ValueOrDefault<bool>(args, "replace_all", false);

  if (path.empty()) return MakeToolRefusal("'path' is required");
  if (ctx.security == nullptr) return MakeToolRefusal("security policy not set");

  std::error_code ec;
  const auto root = std::filesystem::weakly_canonical(
      std::filesystem::path(ctx.security->sandbox_root.value_or("")), ec);
  if (ec) return MakeToolRefusal("cannot resolve sandbox root: " + ctx.security->sandbox_root.value_or(""));

  const auto target = std::filesystem::weakly_canonical(root / path, ec);
  if (ec) return MakeToolRefusal("invalid path: " + ec.message());
  if (!Within(root, target)) {
    return MakeToolRefusal("path outside sandbox root (traversal not allowed): paths are relative "
                       "to '" + root.string() + "'",
                       true);
  }

  if (old_text.empty()) {
    const bool existed = std::filesystem::exists(target, ec);
    if (ec) return MakeToolRefusal("cannot check existence of '" + path + "'");
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec) return MakeToolRefusal("cannot create parent directories for '" + path + "'");
    std::ofstream out(target);
    if (!out.is_open()) return MakeToolRefusal("cannot write to '" + path + "'");
    out << new_text;

    boost::json::object extra{
        {"operation", existed ? "overwritten" : "created"},
        {"bytes_written", static_cast<double>(new_text.size())},
    };
    return MakeToolResultJson(
        true,
        (existed ? "Overwrote" : "Created") + std::string(" '") + path + "' (" +
            std::to_string(new_text.size()) + " bytes)",
        "", 0, false, ToolRefusal::kNone, &extra);
  }

  const bool existed = std::filesystem::exists(target, ec);
  if (ec) return MakeToolRefusal("cannot check existence of '" + path + "'");
  if (!existed) {
    return MakeToolRefusal("cannot edit '" + path + "': file does not exist; use `old` empty to "
                       "create it first");
  }

  std::ifstream file(target);
  if (!file.is_open()) return MakeToolRefusal("cannot open '" + path + "'");
  std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

  const auto positions = FindAllOccurrences(content, old_text);
  if (positions.empty()) {
    return MakeToolRefusal("'old' text not found in '" + path + "'; no change made");
  }

  std::vector<MatchLocation> locations;
  locations.reserve(positions.size());
  for (std::size_t pos : positions) {
    locations.push_back(OffsetToLineColumn(content, pos));
  }

  std::size_t replaced = 0;
  std::size_t cursor = 0;
  std::string result;
  result.reserve(content.size());
  for (std::size_t pos : positions) {
    if (!replace_all && replaced > 0) break;
    result.append(content, cursor, pos - cursor);
    result.append(new_text);
    cursor = pos + old_text.size();
    ++replaced;
  }
  result.append(content, cursor);
  content = std::move(result);

  std::ofstream out(target);
  if (!out.is_open()) return MakeToolRefusal("cannot write to '" + path + "'");
  out << content;

  boost::json::array matches;
  for (const MatchLocation& loc : locations) {
    if (!replace_all && matches.size() >= 1) break;
    boost::json::object m{
        {"line", static_cast<double>(loc.line)},
        {"column", static_cast<double>(loc.column)},
    };
    matches.push_back(std::move(m));
  }
  boost::json::object extra{
      {"operation", replace_all ? "replaced_all" : "replaced_first"},
      {"occurrences", static_cast<double>(replaced)},
      {"matches", std::move(matches)},
  };

  return MakeToolResultJson(
      true,
      "Replaced " + std::to_string(replaced) + " occurrence(s) of `old` in '" + path + "'",
      "", 0, false, ToolRefusal::kNone, &extra);
}

}  // namespace pu::tools
