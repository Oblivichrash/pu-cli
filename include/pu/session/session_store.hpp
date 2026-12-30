// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <filesystem>
#include <memory>
#include <optional>

#include "pu/session/session.hpp"

namespace pu {

// Persists a Session to disk. Session itself knows nothing about file paths,
// schema versions, or backups; those belong here.
class SessionStore {
 public:
  virtual ~SessionStore() = default;

  virtual std::optional<Session> Load(const std::filesystem::path& path) = 0;
  virtual void Save(const std::filesystem::path& path, const Session& session) = 0;
};

// JSON implementation: reads/writes <workspace>/.pu/session.json. A session
// whose schema_version this build does not understand is discarded with a
// backup, never read best-effort.
class JsonSessionStore : public SessionStore {
 public:
  std::optional<Session> Load(const std::filesystem::path& path) override;
  void Save(const std::filesystem::path& path, const Session& session) override;
};

}  // namespace pu
