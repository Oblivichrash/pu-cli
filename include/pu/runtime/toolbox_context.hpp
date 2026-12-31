// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <filesystem>
#include <memory>

#include "pu/core/cancellation.hpp"
#include "pu/core/http_client.hpp"

namespace pu::tools {

class Pager;

}  // namespace pu::tools

namespace pu::runtime {

// Narrow contract the toolbox assembler needs from a Runtime: pager, workspace,
// delegation flag, cancellation token, and shared HTTP client. Runtime
// implements this; the assembler depends on this interface, not on Runtime.
struct ToolboxContext {
  virtual ~ToolboxContext() = default;

  virtual tools::Pager& Pager() = 0;
  virtual std::filesystem::path WorkspaceRoot() const = 0;
  virtual bool IsDelegated() const = 0;
  virtual CancellationToken TurnCancel() = 0;
  virtual std::shared_ptr<pu::http::HttpClient> SharedHttp() = 0;
};

}  // namespace pu::runtime
