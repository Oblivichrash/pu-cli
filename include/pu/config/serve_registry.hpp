// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pu::config {

struct ServeRecord {
  std::string directory;
  std::string bind;
  std::uint16_t port = 0;
  int pid = 0;
  std::string started = "";
};

bool StillRunning(const ServeRecord& record);

std::string ServeRegistryPath();

std::vector<ServeRecord> LiveServeRecords();

std::vector<ServeRecord> OthersAmong(const std::vector<ServeRecord>& records, int pid);

std::string WorkspaceLabel(const std::string& directory);

std::string RegisterServeRecord(const ServeRecord& record);

void UnregisterServeRecord(int pid);

}  // namespace pu::config
