// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include "pu/tools/read_file.hpp"
#include "pu/config/security_policy.hpp"
#include "pu/tools/paging.hpp"
#include "tests/mocks/test_helpers.hpp"

namespace {

using pu::tests::UniqueTempPath;

namespace fs = std::filesystem;

class Workspace {
 public:
  Workspace() : root_(UniqueTempPath("pu_read_file")) {
    fs::create_directories(root_);
  }
  ~Workspace() {
    std::error_code ec;
    fs::remove_all(root_, ec);
  }

  const fs::path& root() const { return root_; }

  fs::path Write(const std::string& name, const std::string& bytes) const {
    const fs::path path = root_ / name;
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return path;
  }

 private:
  fs::path root_;
};

pu::ToolContext ContextFor(const fs::path& sandbox, pu::config::SecurityPolicy& policy) {
  policy.sandbox_root = sandbox.string();
  pu::ToolContext ctx;
  ctx.security = &policy;
  return ctx;
}

boost::json::value Path(const std::string& path) { return boost::json::object{{"path", path}}; }

bool Says(const std::string& reply, const std::string& words) {
  return reply.find(words) != std::string::npos;
}

boost::json::object EnvelopeOf(const std::string& reply) {
  return boost::json::parse(reply).as_object();
}

}  // namespace

TEST_CASE("read_file carries paging guidance in its description", "[read_file]") {
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  REQUIRE(Says(tool.Description(), "at='tail'"));
  REQUIRE(Says(tool.Description(), "page.later"));
  REQUIRE(Says(tool.Description(), "page.earlier"));
  REQUIRE(Says(tool.Description(), "`grep`"));
}

TEST_CASE("A picture is stored and the receipt names it", "[read_file]") {
  Workspace workspace;
  const std::string png("\x89PNG\r\n\x1a\n\x00\x01\x02", 12);
  workspace.Write("shot.png", png);

  pu::config::SecurityPolicy policy;
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  pu::ToolContext ctx = ContextFor(workspace.root(), policy);

  const boost::json::object receipt = EnvelopeOf(tool.Execute(Path("shot.png"), ctx));
  REQUIRE(boost::json::value_to<bool>(receipt.at("success")));

  const boost::json::object attachment = receipt.at("attachment").as_object();
  const std::string source = boost::json::value_to<std::string>(attachment.at("source"));
  REQUIRE(boost::json::value_to<std::string>(attachment.at("media_type")) == "image/png");
  REQUIRE(boost::json::value_to<std::string>(attachment.at("name")) == "shot.png");

  const auto stored = pager.FindPayload(source);
  REQUIRE(stored != nullptr);
  REQUIRE(stored->payload() == png);
  REQUIRE_FALSE(Says(boost::json::serialize(receipt), "iVBORw0KGgo"));
}

TEST_CASE("A text file comes back as a page and can be paged again", "[read_file]") {
  Workspace workspace;
  std::string text;
  for (int i = 1; i <= 200; ++i) text += "line " + std::to_string(i) + "\n";
  workspace.Write("notes.txt", text);

  pu::config::SecurityPolicy policy;
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  pu::ToolContext ctx = ContextFor(workspace.root(), policy);

  const boost::json::object receipt = EnvelopeOf(tool.Execute(Path("notes.txt"), ctx));
  REQUIRE(boost::json::value_to<bool>(receipt.at("success")));
  const std::string output = boost::json::value_to<std::string>(receipt.at("output"));
  REQUIRE(Says(output, "line 1\n"));
  REQUIRE_FALSE(Says(output, "line 200"));
  REQUIRE_FALSE(receipt.contains("attachment"));

  REQUIRE(receipt.contains("buffer"));
  REQUIRE(receipt.contains("lines"));
  REQUIRE(boost::json::value_to<std::size_t>(receipt.at("lines").at("of")) == 200);
  REQUIRE(receipt.contains("read_more"));
}

TEST_CASE("A path outside the sandbox is refused", "[read_file]") {
  Workspace workspace;
  const std::string bytes("secret");
  const fs::path outside = fs::temp_directory_path() / "pu_read_file_outside.txt";
  {
    std::ofstream file(outside, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  }

  pu::config::SecurityPolicy policy;
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  pu::ToolContext ctx = ContextFor(workspace.root(), policy);

  const boost::json::object receipt =
      EnvelopeOf(tool.Execute(Path(outside.string()), ctx));
  REQUIRE_FALSE(boost::json::value_to<bool>(receipt.at("success")));
  REQUIRE(Says(boost::json::value_to<std::string>(receipt.at("error")), "outside"));

  std::error_code ec;
  fs::remove(outside, ec);
}

TEST_CASE("A missing file, an empty file and no path are each refused", "[read_file]") {
  Workspace workspace;
  workspace.Write("empty.txt", "");

  pu::config::SecurityPolicy policy;
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  pu::ToolContext ctx = ContextFor(workspace.root(), policy);

  REQUIRE_FALSE(boost::json::value_to<bool>(
      EnvelopeOf(tool.Execute(Path("absent.txt"), ctx)).at("success")));
  REQUIRE_FALSE(boost::json::value_to<bool>(
      EnvelopeOf(tool.Execute(Path("empty.txt"), ctx)).at("success")));
  REQUIRE_FALSE(boost::json::value_to<bool>(
      EnvelopeOf(tool.Execute(Path(""), ctx)).at("success")));
}

TEST_CASE("A text file without a trailing newline still counts its last line",
          "[read_file]") {
  Workspace workspace;
  workspace.Write("no_newline.txt", "line 1\nline 2\nline 3");

  pu::config::SecurityPolicy policy;
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  pu::ToolContext ctx = ContextFor(workspace.root(), policy);

  const boost::json::object receipt =
      EnvelopeOf(tool.Execute(Path("no_newline.txt"), ctx));
  REQUIRE(boost::json::value_to<bool>(receipt.at("success")));
  REQUIRE(boost::json::value_to<std::size_t>(receipt.at("lines").at("of")) == 3);
}

TEST_CASE("read_file can start at tail and read the last page",
          "[read_file]") {
  Workspace workspace;
  std::string text;
  for (int i = 1; i <= 50; ++i) text += "line " + std::to_string(i) + "\n";
  workspace.Write("notes.txt", text);

  pu::config::SecurityPolicy policy;
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  pu::ToolContext ctx = ContextFor(workspace.root(), policy);

  boost::json::object args = boost::json::object{
      {"path", "notes.txt"}, {"at", "tail"}, {"limit", 10}};
  const boost::json::object receipt = EnvelopeOf(tool.Execute(args, ctx));
  REQUIRE(boost::json::value_to<bool>(receipt.at("success")));
  const std::string output =
      boost::json::value_to<std::string>(receipt.at("output"));
  REQUIRE(Says(output, "line 41\n"));
  REQUIRE(Says(output, "line 50\n"));
  REQUIRE_FALSE(Says(output, "line 1\n"));
}

TEST_CASE("read_file can start at a numbered line and page forward",
          "[read_file]") {
  Workspace workspace;
  std::string text;
  for (int i = 1; i <= 50; ++i) text += "line " + std::to_string(i) + "\n";
  workspace.Write("notes.txt", text);

  pu::config::SecurityPolicy policy;
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  pu::ToolContext ctx = ContextFor(workspace.root(), policy);

  boost::json::object args = boost::json::object{
      {"path", "notes.txt"}, {"at", "21"}, {"limit", 10}};
  const boost::json::object receipt = EnvelopeOf(tool.Execute(args, ctx));
  REQUIRE(boost::json::value_to<bool>(receipt.at("success")));
  const std::string output =
      boost::json::value_to<std::string>(receipt.at("output"));
  REQUIRE(Says(output, "line 21\n"));
  REQUIRE(Says(output, "line 30\n"));
  REQUIRE_FALSE(Says(output, "line 20\n"));
  REQUIRE_FALSE(Says(output, "line 31\n"));
}

TEST_CASE("read_file honors limit to shrink the page",
          "[read_file]") {
  Workspace workspace;
  std::string text;
  for (int i = 1; i <= 50; ++i) text += "line " + std::to_string(i) + "\n";
  workspace.Write("notes.txt", text);

  pu::config::SecurityPolicy policy;
  pu::tools::Pager pager;
  pu::tools::ReadFileTool tool(pager);
  pu::ToolContext ctx = ContextFor(workspace.root(), policy);

  boost::json::object args = boost::json::object{
      {"path", "notes.txt"}, {"at", "head"}, {"limit", 3}};
  const boost::json::object receipt = EnvelopeOf(tool.Execute(args, ctx));
  REQUIRE(boost::json::value_to<bool>(receipt.at("success")));
  const std::string output =
      boost::json::value_to<std::string>(receipt.at("output"));
  REQUIRE(Says(output, "line 1\n"));
  REQUIRE(Says(output, "line 3\n"));
  REQUIRE_FALSE(Says(output, "line 4\n"));

  const boost::json::object lines = receipt.at("lines").as_object();
  REQUIRE(boost::json::value_to<std::size_t>(lines.at("first")) == 1);
  REQUIRE(boost::json::value_to<std::size_t>(lines.at("last")) == 3);
  REQUIRE(boost::json::value_to<std::size_t>(lines.at("of")) == 50);
}
