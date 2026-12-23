// SPDX-License-Identifier: GPL-3.0-only
#include "tools/edit.hpp"

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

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

}  // namespace

std::string EditTool::Name() const { return "edit"; }

std::string EditTool::Description() const {
  return "Precise text replacement, and file creation when `old` is empty. With `old` set, "
         "replaces the first occurrence of `old` with `new` in the file at `path`. With "
         "`old` empty, creates (or overwrites) the file at `path` with the content of `new`. "
         "The path is relative to this workspace's sandbox root (dot-directories such as "
         "`.pu/` are ordinary paths), and a path that resolves outside it is refused. "
         "Returns how many bytes were replaced or written so the caller can verify the change "
         "landed where intended.";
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
                {"description", "Exact text to replace (first occurrence only). Empty to create "
                                "or overwrite the file with `new`."},
            }},
           {"new",
            boost::json::object{
                {"type", "string"},
                {"description", "Replacement text, or file content when `old` is empty"},
            }},
       }},
      {"required", boost::json::array{"path", "old", "new"}},
  };
}

std::string EditTool::Execute(const boost::json::value& args, pu::ToolContext& ctx) {
  const std::string path = json::ValueOrDefault<std::string>(args, "path", "");
  const std::string old_text = json::ValueOrDefault<std::string>(args, "old", "");
  const std::string new_text = json::ValueOrDefault<std::string>(args, "new", "");

  if (path.empty()) return MakeRefusal("'path' is required");
  if (ctx.security == nullptr) return MakeRefusal("security policy not set");

  std::error_code ec;
  const auto root = std::filesystem::weakly_canonical(
      std::filesystem::path(ctx.security->sandbox_root), ec);
  if (ec) return MakeRefusal("cannot resolve sandbox root: " + ctx.security->sandbox_root);

  const auto target = std::filesystem::weakly_canonical(root / path, ec);
  if (ec) return MakeRefusal("invalid path: " + ec.message());
  if (!Within(root, target)) {
    return MakeRefusal("path outside sandbox root (traversal not allowed): paths are relative "
                       "to '" + root.string() + "'",
                       true);
  }

  if (old_text.empty()) {
    // Create (or overwrite) the file with the content of `new`.
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec) return MakeRefusal("cannot create parent directories for '" + path + "'");
    std::ofstream out(target);
    if (!out.is_open()) return MakeRefusal("cannot write to '" + path + "'");
    out << new_text;
    return MakeToolResultJson(
        true, "Wrote " + std::to_string(new_text.size()) + " bytes to '" + path + "'", "", 0);
  }

  std::ifstream file(target);
  if (!file.is_open()) return MakeRefusal("cannot open '" + path + "'");
  std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

  const auto pos = content.find(old_text);
  if (pos == std::string::npos) {
    return MakeRefusal("'old' text not found in '" + path + "'; no change made");
  }

  content.replace(pos, old_text.size(), new_text);

  std::ofstream out(target);
  if (!out.is_open()) return MakeRefusal("cannot write to '" + path + "'");
  out << content;

  return MakeToolResultJson(
      true,
      "Replaced first occurrence of `old` in '" + path + "' (" +
          std::to_string(old_text.size()) + " bytes removed, " +
          std::to_string(new_text.size()) + " bytes added)",
      "", 0);
}

}  // namespace pu::tools
