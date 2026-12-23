// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <string>

#include "pu/config/agent_manager.hpp"
#include "pu/config/agent_summary.hpp"
#include "pu/core/json.hpp"

namespace {

pu::AgentManager AgentManagerOf(const std::string& name, const std::string& description,
                                const std::string& model) {
  pu::config::AgentEntry entry;
  entry.name = name;
  entry.description = description;
  entry.model_binding.product = pu::products::ProductId::kWorkBuddy;
  entry.model_binding.model = model;
  pu::AgentManager agents;
  agents.LoadAgentConfigs({entry});
  return agents;
}

}  // namespace

TEST_CASE("The JSON shape is the one pu agents --json answers with", "[agents]") {
  const boost::json::value json =
      pu::config::AgentAsJson(AgentManagerOf("fast", "the cheap one", "flash"));
  REQUIRE(json.is_object());

  REQUIRE(pu::json::ValueOrDefault<std::string>(json, "name", "") == "fast");
  REQUIRE(pu::json::ValueOrDefault<std::string>(json, "description", "") == "the cheap one");
  REQUIRE(pu::json::ValueOrDefault<std::string>(json, "product", "") == "workbuddy");
  REQUIRE(pu::json::ValueOrDefault<std::string>(json, "model", "") == "flash");

  const boost::json::value bare = pu::config::AgentAsJson(AgentManagerOf("fast", "", "flash"));
  REQUIRE(bare.as_object().contains("description"));
}

TEST_CASE("The lines say what the agent is and which product answers it", "[agents]") {
  const std::string lines =
      pu::config::FormatAgent(AgentManagerOf("fast", "the cheap one", "flash"));
  REQUIRE(lines.rfind("fast\n", 0) == 0);
  REQUIRE(lines.find("the cheap one") != std::string::npos);
  REQUIRE(lines.find("workbuddy / flash") != std::string::npos);
}

TEST_CASE("An empty configuration says so instead of printing nothing", "[agents]") {
  REQUIRE(pu::config::FormatAgent(pu::AgentManager{}) == "No agent is configured.\n");
  REQUIRE(pu::config::AgentAsJson(pu::AgentManager{}).is_null());
}
