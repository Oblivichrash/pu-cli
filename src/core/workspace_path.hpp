// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <filesystem>
#include <string>

namespace pu {

std::filesystem::path ResolveWorkspacePath(const std::filesystem::path& root,
                                           const std::string& configured_path);

}  // namespace pu
