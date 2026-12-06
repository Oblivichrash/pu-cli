// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/logging.hpp"
#include "pu/model/endpoint.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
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

inline int ProcessId() {
#ifdef _WIN32
  return _getpid();
#else
  return static_cast<int>(getpid());
#endif
}

// catch_discover_tests runs each case in its own process, so a fixed name in a shared temp
// directory collides as soon as two cases run at once; the process id keeps them apart.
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

// Several variables, restored together. The order is the reverse of the one they were set
// in, which is what a reader expects of scoped state and what makes a nested scope compose.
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
  // Declared last so it is destroyed first: the saved values go back before the setters do.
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

// The run's root is process-wide, so a case that sets it has to put back what it found. Without
// this, catch_discover_tests running cases in parallel sees one case's temporary directory leak
// into another's `LogDir`.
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

// Whichever shell a build runs commands through, printing a file whole.
inline std::string PrintFileCommand(const std::string& path) {
#ifdef _WIN32
  return "type \"" + path + "\"";
#else
  return "cat \"" + path + "\"";
#endif
}

class ScopedTempDir {
 public:
  explicit ScopedTempDir(const std::string& prefix) {
    static std::atomic<int> seq{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path_ = std::filesystem::temp_directory_path() /
            (prefix + std::to_string(stamp) + "_" + std::to_string(seq.fetch_add(1)));
    std::filesystem::create_directories(path_);
  }

  ~ScopedTempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }

  ScopedTempDir(const ScopedTempDir&) = delete;
  ScopedTempDir& operator=(const ScopedTempDir&) = delete;

  const std::filesystem::path& Path() const { return path_; }

 private:
  std::filesystem::path path_;
};

}  // namespace pu::tests

namespace pu::tests {

// An endpoint pointed at whatever address a test names, with a model that says it was set.
inline model::Endpoint EndpointOfType(model::VendorId type, const std::string& address,
                                     const std::string& key = "") {
  model::Endpoint cfg;
  cfg.vendor = type;
  cfg.protocol = model::DefaultRoute(type).protocol;
  cfg.address = address;
  cfg.model = "the-active-model";
  if (!key.empty()) cfg.api_key = key;
  return cfg;
}

// The same endpoint on a named route, for the products that answer more than one.
inline model::Endpoint EndpointOnProtocol(model::VendorId type, model::Protocol protocol,
                                    const std::string& address, const std::string& key = "") {
  model::Endpoint cfg = EndpointOfType(type, address, key);
  cfg.protocol = protocol;
  return cfg;
}

}  // namespace pu::tests
