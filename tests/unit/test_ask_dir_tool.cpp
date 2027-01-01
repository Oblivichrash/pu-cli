// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <filesystem>
#include <string>

#include "pu/core/tool_result.hpp"
#include "tools/ask_dir_tool.hpp"
#include "tools/tool.hpp"
#include "tests/mocks/test_helpers.hpp"

namespace {

namespace fs = std::filesystem;

bool Says(const std::string& reply, const std::string& words) {
  return reply.find(words) != std::string::npos;
}

using Args = boost::json::object;
using Allowed = std::vector<std::string>;

boost::json::value Ask(const std::string& who, const std::string& prompt) {
  return boost::json::object{{"ask", who}, {"prompt", prompt}};
}

}  // namespace

TEST_CASE("an ask_dir result carries who answered", "[ask_dir]") {
  const boost::json::object extra{
      {"agent", boost::json::object{{"name", "reviewer"}, {"model", "qwen2.5:0.5b"}}}};
  const std::string raw = pu::MakeToolResultJson(true, "the answer", "", 0, false,
                                                        pu::ToolRefusal::kNone, &extra);
  const auto parsed = pu::ParseToolResult(raw);
  REQUIRE(parsed.valid);
  REQUIRE(boost::json::value_to<std::string>(parsed.agent.at("name")) == "reviewer");
  REQUIRE(boost::json::value_to<std::string>(parsed.agent.at("model")) == "qwen2.5:0.5b");
}

TEST_CASE("ask_dir names itself as a tool the model can see", "[ask_dir]") {
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{"reader", "reviewer"});
  REQUIRE(tool.Name() == "ask_dir");
  REQUIRE(Says(tool.Description(), "only its answer"));
  REQUIRE(Says(tool.Description(), "passed on, not restated"));

  const boost::json::value schema = tool.ParametersSchema();
  const boost::json::object& properties = schema.at("properties").as_object();
  REQUIRE(properties.contains("ask"));
  REQUIRE(properties.contains("prompt"));
  REQUIRE_FALSE(properties.contains("agent"));
  REQUIRE_FALSE(properties.contains("dir"));
  REQUIRE(schema.at("required").as_array().size() == 2);

  REQUIRE(Says(boost::json::serialize(properties.at("ask")), "reader, reviewer"));
}

TEST_CASE("The page says a directory needs its own table before it is asked", "[ask_dir]") {
  pu::tools::AskDirTool reached(fs::current_path(), Allowed{"reader"});
  pu::tools::AskDirTool alone(fs::current_path(), Allowed{});

  REQUIRE(Says(reached.Description(), "edit"));
  REQUIRE(Says(reached.Description(), "refused rather than answered"));
  for (const auto* tool : {&reached, &alone}) {
    const boost::json::value schema = tool->ParametersSchema();
    const std::string ask = boost::json::serialize(schema.at("properties").at("ask"));
    REQUIRE(Says(ask, ".pu/agents.json"));
    REQUIRE(Says(ask, "nothing creates it for you"));
  }
}

TEST_CASE("An agent that may ask nobody is offered only a directory", "[ask_dir]") {
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{});
  const boost::json::value schema = tool.ParametersSchema();
  const boost::json::object& properties = schema.at("properties").as_object();

  REQUIRE(properties.contains("ask"));
  REQUIRE_FALSE(Says(boost::json::serialize(properties.at("ask")), "one of"));
  REQUIRE(schema.at("required").as_array().size() == 2);
}

TEST_CASE("ask_dir reads an allowed name as a child agent", "[ask_dir]") {
  const fs::path root = pu::tests::UniqueTempPath("pu_ask_dir_named_child");
  const fs::path child = root / "reader";
  fs::create_directories(child);

  pu::tools::AskDirTool tool(root, Allowed{"reader"});
  pu::ToolContext ctx;

  const std::string reply = tool.Execute(Ask("reader", "hi"), ctx);
  REQUIRE(Says(reply, "reader"));
  REQUIRE(Says(reply, "no .pu/agents.json"));
  REQUIRE_FALSE(Says(reply, "cannot resolve the directory"));
  REQUIRE_FALSE(Says(reply, "relative to this one"));

  fs::remove_all(root);
}

TEST_CASE("ask_dir refuses an agent it was not told it may ask", "[ask_dir]") {
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{"reader"});
  pu::ToolContext ctx;

  const std::string reply =
      tool.Execute(boost::json::object{{"ask", "stranger"}, {"prompt", "hi"}}, ctx);

  REQUIRE(Says(reply, "stranger"));
}

TEST_CASE("ask_dir refuses to ask a named agent when it may ask none", "[ask_dir]") {
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{});
  pu::ToolContext ctx;

  const std::string reply =
      tool.Execute(boost::json::object{{"ask", "reader"}, {"prompt", "hi"}}, ctx);

  REQUIRE(Says(reply, "reader"));
}


TEST_CASE("a refused ask_dir says how to recover and adds no spending", "[ask_dir]") {
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{});
  pu::ToolContext ctx;
  pu::ToolContext::Spending spent;
  ctx.spent = &spent;

  const std::string refused = tool.Execute(Ask("ghost-directory-that-is-not-here", "hi"), ctx);
  REQUIRE(Says(refused, "no .pu/agents.json"));
  REQUIRE(Says(refused, "edit"));
  REQUIRE(Says(refused, "then ask again"));
  CHECK(spent.usage.prompt_tokens == 0);
  CHECK(spent.usage.completion_tokens == 0);
  CHECK(spent.usage.cost.Empty());
  CHECK(spent.turns == 0);
}

TEST_CASE("ask_dir refuses a call naming neither an agent nor a directory", "[ask_dir]") {
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{"reader"});
  pu::ToolContext ctx;

  const std::string reply = tool.Execute(boost::json::object{{"prompt", "hi"}}, ctx);
  REQUIRE(Says(reply, "Name who answers"));
}

TEST_CASE("ask_dir takes an absolute path as a directory of its own", "[ask_dir]") {
  const fs::path elsewhere = pu::tests::UniqueTempPath("pu_ask_dir_absolute_target");
  fs::create_directories(elsewhere);
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{"reader"});
  pu::ToolContext ctx;

  REQUIRE(elsewhere.is_absolute());
  const std::string reply = tool.Execute(Ask(elsewhere.string(), "hi"), ctx);
  REQUIRE(Says(reply, "no .pu/agents.json"));
  REQUIRE_FALSE(Says(reply, "relative to this one"));

  fs::remove_all(elsewhere);
}

TEST_CASE("ask_dir will not climb out of the directory it was given", "[ask_dir]") {
  const fs::path root = fs::current_path() / "some" / "nested" / "place";
  pu::tools::AskDirTool tool(root, Allowed{"reader"});
  pu::ToolContext ctx;

  const std::string reply = tool.Execute(Ask("../../../..", "hi"), ctx);
  REQUIRE(Says(reply, "outside"));
  REQUIRE(Says(reply, "under here"));
  REQUIRE(Says(reply, "delegates"));
}

TEST_CASE("ask_dir refuses to ask the directory it is already in", "[ask_dir]") {
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{"reader"});
  pu::ToolContext ctx;

  const std::string reply = tool.Execute(Ask(".", "hi"), ctx);
  REQUIRE(Says(reply, "ask the question here"));
}

TEST_CASE("ask_dir refuses an empty question", "[ask_dir]") {
  pu::tools::AskDirTool tool(fs::current_path(), Allowed{"reader"});
  pu::ToolContext ctx;

  REQUIRE(Says(tool.Execute(Ask("somewhere", ""), ctx), "required"));
  REQUIRE(Says(tool.Execute(Ask("", ""), ctx), "required"));
}
