// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <atomic>
#include <memory>

namespace pu {

// Forward-declared so this header, which every module includes, does not pull
// Boost.Asio into every translation unit. The definition lives in
// src/core/cancellation.cpp.
class CancellationSignal;

struct CancellationState {
  std::atomic<bool> cancelled{false};
  std::shared_ptr<CancellationSignal> signal;
};

class CancellationToken;

class CancellationSource {
 public:
  CancellationSource();
  explicit CancellationSource(std::shared_ptr<CancellationState> state)
      : state_(std::move(state)) {}

  void Request();

  bool IsRequested() const {
    return state_ && state_->cancelled.load(std::memory_order_acquire);
  }

  CancellationToken Token() const;

  void Reset();

  explicit operator bool() const noexcept { return state_ != nullptr; }

 private:
  std::shared_ptr<CancellationState> state_;
};

class CancellationToken {
 public:
  CancellationToken() = default;
  explicit CancellationToken(std::shared_ptr<CancellationState> state)
      : state_(std::move(state)) {}

  bool IsCancelled() const {
    return state_ && state_->cancelled.load(std::memory_order_acquire);
  }

  static CancellationToken None() { return CancellationToken{}; }

  explicit operator bool() const noexcept { return state_ != nullptr; }

 private:
  std::shared_ptr<CancellationState> state_;

  friend class CancellationSource;
};

inline CancellationToken CancellationSource::Token() const {
  return CancellationToken{state_};
}

CancellationSource MakeCancellationSource();

}  // namespace pu
