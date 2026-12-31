// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/session_store.hpp"

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <spdlog/spdlog.h>

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/session/error.hpp"
#include "pu/session/graph.hpp"

namespace pu {

namespace {

void BackupUnreadableSession(const std::filesystem::path& path, const std::string& reason) {
  std::error_code ec;
  auto backup_path = path;
  backup_path += ".bak";

  std::filesystem::remove(backup_path, ec);
  std::error_code rename_ec;
  std::filesystem::rename(path, backup_path, rename_ec);
  if (rename_ec) {
    std::filesystem::remove(path, ec);
    spdlog::error("failed to back up session.json: {}", rename_ec.message());
  }

  spdlog::error(
      "session.json cannot be loaded by this build, so it is discarded and a fresh conversation starts.\n"
      "  file:    {}\n"
      "  backup:  {}\n"
      "  reason:  {}",
      path.string(), backup_path.string(), reason);
}

}  // namespace

std::optional<Session> JsonSessionStore::Load(const std::filesystem::path& path) {
  if (!std::filesystem::exists(path)) return std::nullopt;

  boost::json::value j;
  {
    std::ifstream file(path);
    if (!file.is_open()) return std::nullopt;

    try {
      file >> j;
    } catch (const std::exception& e) {
      BackupUnreadableSession(path, std::string("body does not parse: ") + e.what());
      return std::nullopt;
    }
  }

  auto session = Session::Deserialize(j);
  if (session) return std::make_optional<Session>(std::move(*session));

  std::string reason;
  if (!json::HasKey(j, "schema_version")) {
    reason = "missing schema_version";
  } else if (const int version = json::ValueOrDefault<int>(j, "schema_version", 0);
             version != kSessionSchemaVersion) {
    reason = "schema_version " + std::to_string(version) + ", this build reads " +
             std::to_string(kSessionSchemaVersion);
  } else {
    reason = "history is not node storage";
  }
  BackupUnreadableSession(path, reason);
  return std::nullopt;
}

void JsonSessionStore::Save(const std::filesystem::path& path, const Session& session) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream file(path);
  if (file.is_open()) {
    file << pu::json::PrettyPrint(session.Serialize());
  } else {
    spdlog::warn("Failed to write session file: {}", path.string());
  }
}

}  // namespace pu
