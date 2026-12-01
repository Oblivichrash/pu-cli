// SPDX-License-Identifier: GPL-3.0-only
#include "pu/agent_tools/read_file.hpp"

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace pu::agent_tools {

namespace {

// Compares paths by component rather than by string prefix: `/tmp/safe-evil` starts with
// `/tmp/safe` and is not inside it. The same rule `write_file` states, for the same reason.
bool Within(const std::filesystem::path& root, const std::filesystem::path& target) {
  auto r = root.begin();
  auto t = target.begin();
  for (; r != root.end(); ++r, ++t) {
    if (t == target.end() || *r != *t) return false;
  }
  return true;
}

// The media type a path's bytes are, from the name rather than from sniffing them. A picture's
// magic number and a text file's absence of one are both guesses; the extension is what the
// person who named the file already decided, and disagreeing with them is how a `.dat` that
// happens to start with `{` gets read as JSON.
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
  // The one thing a model gets wrong here is asking for a picture without asking for anything
  // else: the call returns the picture and a line saying what was opened, and only the second
  // of those is words. Stated here rather than discovered by burning a turn.
  return "Open a file into the conversation. A picture comes back attached to the next request "
         "so you can look at it; a text file comes back as text, one page at a time, and paging "
         "it costs no second read. The path is relative to this workspace's sandbox root, and a "
         "path that resolves outside it is refused.";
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
       }},
      {"required", boost::json::array{"path"}},
  };
}

std::string ReadFileTool::Execute(const boost::json::value& args, pu::ToolContext& ctx) {
  const std::string named = json::ValueOrDefault<std::string>(args, "path", "");
  if (named.empty()) return MakeRefusal("A path is required", true);

  const std::filesystem::path root = ctx.security != nullptr && !ctx.security->sandbox_root.empty()
                                         ? std::filesystem::path(ctx.security->sandbox_root)
                                         : std::filesystem::current_path();
  std::error_code ec;
  const std::filesystem::path target = std::filesystem::weakly_canonical(root / named, ec);
  if (ec) return MakeRefusal("cannot resolve '" + named + "': " + ec.message());
  if (!Within(std::filesystem::weakly_canonical(root, ec), target) || ec) {
    return MakeRefusal("'" + named +
                           "' is outside this workspace's sandbox root, so it is not a file this "
                           "agent may open",
                       true);
  }

  std::ifstream file(target, std::ios::binary);
  if (!file.is_open()) return MakeRefusal("cannot open '" + named + "'");
  std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if (bytes.empty()) return MakeRefusal("'" + named + "' is empty, so there is nothing to read");

  const std::string media_type = MediaTypeOf(target);
  const std::string name = target.filename().string();

  if (LooksPictorial(media_type)) {
    // Stored, not returned: the model is told what was opened, and the next request carries the
    // picture itself. A base64 body in the receipt would be the same bytes the provider is about
    // to receive, written twice and paid for once more on every later round.
    const auto stored = pager_.Attach(std::move(bytes), media_type, name);
    if (stored == nullptr) {
      return MakeRefusal("'" + name + "' is larger than this workspace's bound for " +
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
                              "", 0, false, Refusal::kNone, &extra);
  }

  if (media_type.empty() || media_type != "text/plain") {
    return MakeRefusal("'" + name +
                       "' is neither a picture this build can show nor a text file it can page. "
                       "Read it with execute_bash instead if you know what it is");
  }

  // Text goes through the store like a command's output: the same page size, the same cursors,
  // and `at` reads page two without touching the disk again.
  core::Captured captured{.text = std::move(bytes), .extent = {}};
  captured.extent.lines = static_cast<std::size_t>(
      std::count(captured.text.begin(), captured.text.end(), '\n'));
  captured.extent.retained = captured.extent.lines;
  captured.extent.bytes = captured.text.size();
  core::Verdict verdict;
  verdict.command = "read_file " + name;
  verdict.ok = true;
  const auto stored = pager_.Store(std::move(captured), std::move(verdict));

  const std::size_t lines = std::min(pager_.budget().page_lines, pager_.budget().max_lines);
  const paging::Page page = paging::Read(*stored, paging::Anchor::Head(), lines,
                                         pager_.budget().page_bytes);
  boost::json::object extra = paging::Envelope(*stored, page);
  return MakeToolResultJson(true, page.text, "", 0, false, Refusal::kNone, &extra);
}

}  // namespace pu::agent_tools
