// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <memory>
#include <string>

#include "pu/runtime/executor.hpp"
#include "pu/paging/paging.hpp"
#include "pu/agent_tools/bash.hpp"

namespace {

using pu::ToolContext;
namespace config = pu::config;
namespace agent_tools = pu::agent_tools;

pu::paging::Pager& Store() {
  static pu::paging::Pager pager;
  return pager;
}

ToolContext ContextNeedingApproval(const config::SecurityPolicy& policy) {
  ToolContext ctx;
  ctx.security = &policy;
  return ctx;
}

config::SecurityPolicy PolicyNaming(const std::string& pattern) {
  config::SecurityPolicy policy;
  policy.sandbox_root = ".";
  policy.approval_patterns = {pattern};
  return policy;
}

}  // namespace

TEST_CASE("A command the policy parks for approval is refused when nobody can answer",
          "[tools][refusal]") {
  const config::SecurityPolicy policy = PolicyNaming("my_script");
  ToolContext ctx = ContextNeedingApproval(policy);
  agent_tools::BashTool tool(policy.sandbox_root, Store());

  const std::string raw = tool.Execute(boost::json::object{{"command", "my_script --go"}}, ctx);

  const agent_tools::ToolResult parsed = agent_tools::ParseToolResult(raw);
  REQUIRE(parsed.valid);
  REQUIRE(parsed.blocked);
  REQUIRE(parsed.refusal == agent_tools::Refusal::kNobodyToAsk);
  REQUIRE(parsed.error.find("no approval channel") != std::string::npos);
}

TEST_CASE("The same policy leaves a command it does not name alone", "[tools][refusal]") {
  const config::SecurityPolicy policy = PolicyNaming("my_script");
  ToolContext ctx = ContextNeedingApproval(policy);
  agent_tools::BashTool tool(policy.sandbox_root, Store());

  const std::string raw = tool.Execute(boost::json::object{{"command", "true"}}, ctx);
  const agent_tools::ToolResult parsed = agent_tools::ParseToolResult(raw);

  REQUIRE(parsed.valid);
  REQUIRE_FALSE(parsed.blocked);
  REQUIRE(parsed.refusal == agent_tools::Refusal::kNone);
}
