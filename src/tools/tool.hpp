// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

#include "pu/core/cancellation.hpp"
#include "pu/core/tool_result.hpp"
#include "pu/core/tool_types.hpp"

namespace pu {

class Tool {
 public:
  virtual ~Tool() = default;

  virtual std::string Name() const = 0;
  virtual std::string Description() const = 0;
  virtual boost::json::value ParametersSchema() const = 0;
  virtual std::string Execute(const boost::json::value& args, ToolContext& ctx) = 0;

  // A turn's cancellation token; tools that can be cancelled override this.
  virtual void SetCancellationToken(CancellationToken /*token*/) {}
};

}  // namespace pu
