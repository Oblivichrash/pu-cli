// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// The catalogue a lister reads is quasi-static upstream data, and one address's
// catalogue serves every model on it. Reading it again per call point made the
// network a hot-path cost and one upstream failure felt N times. The retention
// policy is transport-shared, not a product's: an hour on success, five minutes of
// empty on failure so a flapping upstream is felt once, not by every caller.

#include "pu/products/model_binding.hpp"

#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace pu::llm {

struct CatalogueKey {
  std::string product;
  std::string address;
  std::string api_key;

  friend bool operator<(const CatalogueKey& a, const CatalogueKey& b) {
    return std::tie(a.product, a.address, a.api_key) <
           std::tie(b.product, b.address, b.api_key);
  }
};

class CatalogueCache {
 public:
  struct Entry {
    std::vector<products::ModelEntry> models;
    std::chrono::steady_clock::time_point read_at;
    bool failed = false;
  };

  static CatalogueCache& Instance() {
    static CatalogueCache cache;
    return cache;
  }

  // A fresh entry, or nothing when the one stored has passed its retention.
  std::optional<Entry> Find(const CatalogueKey& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto it = entries_.find(key);
    if (it == entries_.end()) return std::nullopt;
    const auto ttl = it->second.failed ? kFailedRetention : kSuccessRetention;
    if (std::chrono::steady_clock::now() - it->second.read_at > ttl) {
      entries_.erase(it);
      return std::nullopt;
    }
    return it->second;
  }

  void Store(const CatalogueKey& key, std::vector<products::ModelEntry> models) {
    const std::lock_guard<std::mutex> lock(mutex_);
    entries_[key] = Entry{std::move(models), std::chrono::steady_clock::now(), false};
  }

  void StoreFailure(const CatalogueKey& key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    entries_[key] = Entry{{}, std::chrono::steady_clock::now(), true};
  }

  // Sets what the cache answers without asking the wire. Production never calls
  // it; tests do, so a case about the wire is not also a case about a stale cache.
  void Clear() { entries_.clear(); }

 private:
  CatalogueCache() = default;

  static constexpr std::chrono::minutes kSuccessRetention{60};
  static constexpr std::chrono::minutes kFailedRetention{5};

  std::mutex mutex_;
  std::map<CatalogueKey, Entry> entries_;
};

// Test seam: empties the process-wide catalogue cache.
void ResetCatalogueCache();

}  // namespace pu::llm
