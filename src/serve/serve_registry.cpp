// SPDX-License-Identifier: GPL-3.0-only
#include "pu/serve/serve_registry.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace pu::serve {
namespace {

std::vector<std::string> Segments(const std::string& directory) {
  std::vector<std::string> parts;
  for (const auto& part : std::filesystem::path(directory).lexically_normal()) {
    const std::string text = part.string();
    if (text.empty() || text == "/" || text == "." || text == "..") continue;
    parts.push_back(text);
  }
  return parts;
}

}  // namespace

std::string WorkspaceLabel(const std::string& directory) {
  const std::vector<std::string> parts = Segments(directory);
  if (parts.empty()) return directory;
  if (parts.size() == 1) return parts.front();
  return parts[parts.size() - 2] + "/" + parts.back();
}

}  // namespace pu::serve
