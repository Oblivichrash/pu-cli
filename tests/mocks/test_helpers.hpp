// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/logging.hpp"
#include "pu/products/model_binding.hpp"
#include "pu/session/session.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace pu::tests {

// The append the tests read by: a role and its words, shaped the way a turn stores them.
inline void Append(pu::Conversation& conversation, const std::string& role,
                   const std::string& text) {
  pu::ChatMessage msg;
  msg.role = role;
  if (role == pu::kAssistantRole) {
    msg.output_blocks.push_back(
        pu::OutputBlock{pu::OutputBlock::Kind::kText, text, {}, {}, {}});
  } else {
    msg.SetText(text);
  }
  conversation.Append(msg);
}

inline int ProcessId() {
#ifdef _WIN32
  return _getpid();
#else
  return static_cast<int>(getpid());
#endif
}

inline std::filesystem::path UniqueTempPath(const std::string& stem) {
  static std::atomic<int> counter{0};
  return std::filesystem::temp_directory_path() /
         (stem + "_" + std::to_string(ProcessId()) + "_" + std::to_string(counter++));
}

class ScopedEnvVar {
 public:
  ScopedEnvVar(const std::string& name, const std::string& value) : name_(name) {
    const char* prev = std::getenv(name.c_str());
    had_prev_ = (prev != nullptr);
    if (had_prev_) prev_ = prev;
    Set(value);
  }

  ~ScopedEnvVar() {
    if (had_prev_)
      Set(prev_);
    else
      Unset();
  }

 private:
  void Set(const std::string& value) {
#ifdef _WIN32
    _putenv_s(name_.c_str(), value.c_str());
#else
    setenv(name_.c_str(), value.c_str(), 1);
#endif
  }

  void Unset() {
#ifdef _WIN32
    _putenv_s(name_.c_str(), "");
#else
    unsetenv(name_.c_str());
#endif
  }

  std::string name_;
  std::string prev_;
  bool had_prev_ = false;
};

class ScopedEnvironment {
 public:
  using Entries = std::vector<std::pair<std::string, std::string>>;

  explicit ScopedEnvironment(Entries entries) {
    for (const auto& [name, value] : entries) {
      saved_.emplace_back(name, std::make_unique<ScopedEnvVar>(name, value));
    }
  }

  ScopedEnvironment(const ScopedEnvironment&) = delete;
  ScopedEnvironment& operator=(const ScopedEnvironment&) = delete;

 private:
  std::vector<std::pair<std::string, std::unique_ptr<ScopedEnvVar>>> saved_;
};

class ScopedWorkingDir {
 public:
  explicit ScopedWorkingDir(const std::filesystem::path& dir)
      : original_(std::filesystem::current_path()) {
    std::filesystem::current_path(dir);
  }

  ~ScopedWorkingDir() {
    std::error_code ec;
    std::filesystem::current_path(original_, ec);
  }

  ScopedWorkingDir(const ScopedWorkingDir&) = delete;
  ScopedWorkingDir& operator=(const ScopedWorkingDir&) = delete;

 private:
  std::filesystem::path original_;
};

class ScopedWorkspaceRoot {
 public:
  explicit ScopedWorkspaceRoot(const std::filesystem::path& root) : original_(pu::WorkspaceRoot()) {
    pu::SetWorkspaceRoot(root);
  }

  ~ScopedWorkspaceRoot() { pu::SetWorkspaceRoot(original_); }

  ScopedWorkspaceRoot(const ScopedWorkspaceRoot&) = delete;
  ScopedWorkspaceRoot& operator=(const ScopedWorkspaceRoot&) = delete;

 private:
  std::filesystem::path original_;
};

inline std::string PrintFileCommand(const std::string& path) {
#ifdef _WIN32
  return "type \"" + path + "\"";
#else
  return "cat \"" + path + "\"";
#endif
}

// Owns a unique temp directory for the lifetime of a test. Declare it before any Runtime or
// socket that writes there so they are destroyed before cleanup on Windows.
class ScopedTempDir {
 public:
  explicit ScopedTempDir(const std::string& prefix) : path_(UniqueTempPath(prefix)) {
    std::filesystem::create_directories(path_);
  }

  ~ScopedTempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
    if (ec) {
      std::cerr << "ScopedTempDir cleanup failed for " << path_ << ": " << ec.message() << '\n';
    }
  }

  ScopedTempDir(const ScopedTempDir&) = delete;
  ScopedTempDir& operator=(const ScopedTempDir&) = delete;

  const std::filesystem::path& Path() const { return path_; }

 private:
  std::filesystem::path path_;
};

}  // namespace pu::tests

namespace pu::tests {

inline products::ModelBinding ModelBindingOnProtocol(products::ProductId type, products::Protocol protocol,
                                    const std::string& address, const std::string& key = "") {
  products::ModelBinding cfg;
  cfg.product = type;
  cfg.protocol = protocol;
  cfg.address = address;
  cfg.model = "the-active-model";
  if (!key.empty()) {
    cfg.api_key = key;
  } else if (products::RouteKeyRequired(type, protocol)) {
    // A route that reads a key is given one, so a test about the wire is not
    // also a test about the key.
    cfg.api_key = "test-key";
  }
  return cfg;
}

inline products::ModelBinding ModelBindingOfType(products::ProductId type, const std::string& address,
                                     const std::string& key = "") {
  return ModelBindingOnProtocol(type, products::DefaultRoute(type).protocol, address, key);
}

}  // namespace pu::tests
