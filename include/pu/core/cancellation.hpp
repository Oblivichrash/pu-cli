// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/asio/cancellation_signal.hpp>

#include <atomic>
#include <memory>

namespace pu {

struct CancellationState {
  std::atomic<bool> cancelled{false};
  std::shared_ptr<boost::asio::cancellation_signal> signal;
};

class CancellationToken;

class CancellationSource {
 public:
  CancellationSource() = default;
  explicit CancellationSource(std::shared_ptr<CancellationState> state)
      : state_(std::move(state)) {}

  void Request() {
    if (!state_ || state_->cancelled.exchange(true, std::memory_order_acq_rel)) return;
    state_->signal->emit(boost::asio::cancellation_type::all);
  }

  bool IsRequested() const {
    return state_ && state_->cancelled.load(std::memory_order_acquire);
  }

  CancellationToken Token() const;

  void Reset() {
    state_ = std::make_shared<CancellationState>();
    state_->signal = std::make_shared<boost::asio::cancellation_signal>();
  }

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

inline CancellationSource MakeCancellationSource() {
  auto state = std::make_shared<CancellationState>();
  state->signal = std::make_shared<boost::asio::cancellation_signal>();
  return CancellationSource{std::move(state)};
}

}  // namespace pu
