// SPDX-License-Identifier: GPL-3.0-only


#include "pu/app/cli.hpp"

#include "app/cli_status.hpp"

#include <boost/json.hpp>

#include <iostream>
#include <string>

#include "pu/app/agent_summary.hpp"
#include "pu/runtime/runtime.hpp"

namespace pu::cli {


int RunDelegate(const std::string& agent, const std::string& prompt, Runtime& runtime,
                bool show_usage) {
  DelegationResult result;
  {
    Delegation request;
    request.agent = agent;
    request.prompt = prompt;
    try {
      runtime.Initialize();
    } catch (const std::exception& e) {
      std::cerr << e.what() << "\n";
      return status::kUsage;
    }
    result = runtime.Delegate(request);
  }

  if (!result.error.empty()) {
    std::cerr << result.error << "\n";
    return status::kUsage;
  }
  std::cout << result.answer << "\n";
  if (show_usage) {
    std::cerr << "usage: " << result.usage.turns << " turn(s), " << result.usage.prompt_tokens
              << " prompt tokens, " << result.usage.completion_tokens << " completion tokens";
    if (result.usage.cost) {
      std::cerr << ", " << result.usage.cost->amount << " " << result.usage.cost->unit;
    }
    std::cerr << "\n";
  }
  return status::kOk;
}

int RunAgents(Runtime& runtime, bool as_json) {
  const app::AgentSummary agent = app::SummarizeAgent(runtime.Agents());
  if (as_json) {
    std::cout << boost::json::serialize(app::AgentAsJson(agent)) << "\n";
  } else {
    std::cout << app::FormatAgent(agent);
  }
  return status::kOk;
}

}  // namespace pu::cli
