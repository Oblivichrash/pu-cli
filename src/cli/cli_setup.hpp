// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <filesystem>
#include <optional>

#include "config/agent_setup.hpp"

namespace pu::cli {

std::optional<config::SetupChoice> RunSetupWizard(const std::filesystem::path& workspace);

}  // namespace pu::cli
