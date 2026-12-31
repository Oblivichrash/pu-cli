// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <memory>
#include <string>

#include "pu/runtime/executor.hpp"
#include "pu/config/agents.hpp"
#include "pu/core/tool_result.hpp"
#include "tools/paging.hpp"
#include "tools/bash.hpp"

namespace {

using pu::SecurityPolicy;
using pu::ToolContext;
using pu::ParseToolResult;
using pu::ToolRefusal;
using pu::ToolResult;
namespace config = pu::config;
namespace tools = pu::tools;

pu::tools::Pager& Store() {
  static pu::tools::Pager pager;
  return pager;
}

ToolContext ContextNeedingApproval(const SecurityPolicy& policy) {
  ToolContext ctx;
  ctx.security = &policy;
  return ctx;
}

SecurityPolicy PolicyNaming(const std::string& pattern) {
  SecurityPolicy policy;
  policy.sandbox_root = ".";
  policy.approval_patterns = {pattern};
  return policy;
}

}  // namespace

TEST_CASE("A command the policy parks for approval is refused when nobody can answer",
          "[tools][refusal]") {
  const SecurityPolicy policy = PolicyNaming("my_script");
  ToolContext ctx = ContextNeedingApproval(policy);
  tools::BashTool tool(*policy.sandbox_root, Store());

  const std::string raw = tool.Execute(boost::json::object{{"command", "my_script --go"}}, ctx);

  const ToolResult parsed = ParseToolResult(raw);
  REQUIRE(parsed.valid);
  REQUIRE(parsed.blocked);
  REQUIRE(parsed.refusal == ToolRefusal::kNobodyToAsk);
  REQUIRE(parsed.error.find("no approval channel") != std::string::npos);
}

TEST_CASE("The same policy leaves a command it does not name alone", "[tools][refusal]") {
  const SecurityPolicy policy = PolicyNaming("my_script");
  ToolContext ctx = ContextNeedingApproval(policy);
  tools::BashTool tool(*policy.sandbox_root, Store());

  const std::string raw = tool.Execute(boost::json::object{{"command", "true"}}, ctx);
  const ToolResult parsed = ParseToolResult(raw);

  REQUIRE(parsed.valid);
  REQUIRE_FALSE(parsed.blocked);
  REQUIRE(parsed.refusal == ToolRefusal::kNone);
}
