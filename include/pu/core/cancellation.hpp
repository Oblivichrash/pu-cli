// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/error.hpp"

#include <boost/asio.hpp>
#include <boost/asio/cancellation_signal.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <variant>

namespace pu {

// Forward declaration
class CancellationToken;

// Shared state between a source and all of its tokens.
struct CancellationState {
  std::atomic<bool> cancelled{false};
  std::shared_ptr<boost::asio::cancellation_signal> signal;
};

// A source that can trigger cancellation
class CancellationSource {
 public:
  CancellationSource() = default;
  explicit CancellationSource(std::shared_ptr<CancellationState> state)
      : state_(std::move(state)) {}

  // Request cancellation
  void Request() {
    if (state_) {
      state_->cancelled.store(true, std::memory_order_release);
      state_->signal->emit(boost::asio::cancellation_type::all);
    }
  }

  // Check if cancellation was requested
  bool IsRequested() const {
    return state_ && state_->cancelled.load(std::memory_order_acquire);
  }

  // Get the underlying signal for advanced use
  boost::asio::cancellation_signal* GetSignal() {
    return state_ ? state_->signal.get() : nullptr;
  }

  // Create a token from this source
  CancellationToken Token() const;

  // Combine multiple sources: cancels when ANY source cancels
  static CancellationSource Merge(std::initializer_list<CancellationSource> sources);

  // Reset to a fresh, non-cancelled state
  void Reset() {
    state_ = std::make_shared<CancellationState>();
    state_->signal = std::make_shared<boost::asio::cancellation_signal>();
  }

  explicit operator bool() const noexcept { return state_ != nullptr; }

 private:
  std::shared_ptr<CancellationState> state_;
};

// A token that can be polled or awaited for cancellation
class CancellationToken {
 public:
  CancellationToken() = default;
  explicit CancellationToken(std::shared_ptr<CancellationState> state)
      : state_(std::move(state)) {}

  // Check if cancellation was requested (non-blocking)
  bool IsCancelled() const {
    return state_ && state_->cancelled.load(std::memory_order_acquire);
  }

  // Throw if cancelled (for synchronous code)
  void ThrowIfCancelled() const {
    if (IsCancelled()) {
      throw std::system_error{pu::core::make_error_code(pu::core::errc::cancelled),
                              "operation cancelled"};
    }
  }

  // Poll with callback (for async code that can't co_await)
  void Poll(std::function<void()> on_cancelled) const {
    if (state_ && state_->signal) {
      state_->signal->slot().assign([cb = std::move(on_cancelled)](auto) { cb(); });
    }
  }

  // Co_await this token - suspends until cancelled
  struct Awaiter {
    std::shared_ptr<CancellationState> state_;

    bool await_ready() const noexcept {
      return state_ && state_->cancelled.load(std::memory_order_acquire);
    }

    void await_suspend(std::coroutine_handle<> handle) const {
      if (state_ && state_->signal) {
        state_->signal->slot().assign([handle](auto) { handle.resume(); });
      }
    }

    void await_resume() const noexcept {}
  };

  Awaiter operator co_await() const noexcept { return Awaiter{state_}; }

  // Create a child token that cancels when this token cancels
  CancellationToken Child() const { return CancellationToken{state_}; }

  // Combine with another token: cancels when EITHER cancels
  CancellationToken Or(const CancellationToken& other) const;

  // Create a token that cancels after a duration
  static CancellationToken After(std::chrono::steady_clock::duration duration,
                                 boost::asio::io_context& ioc);

  // Create a token that cancels at a time point
  static CancellationToken At(std::chrono::steady_clock::time_point deadline,
                              boost::asio::io_context& ioc);

  // Never-cancelling token
  static CancellationToken None() { return CancellationToken{}; }

  // Get underlying signal for advanced use
  boost::asio::cancellation_signal* GetSignal() const {
    return state_ ? state_->signal.get() : nullptr;
  }

  explicit operator bool() const noexcept { return state_ != nullptr; }

 private:
  std::shared_ptr<CancellationState> state_;

  friend class CancellationSource;
};

// Implementation of CancellationSource::Token
inline CancellationToken CancellationSource::Token() const {
  return CancellationToken{state_};
}

// Create a source with an associated signal
inline CancellationSource MakeCancellationSource() {
  auto state = std::make_shared<CancellationState>();
  state->signal = std::make_shared<boost::asio::cancellation_signal>();
  return CancellationSource{state};
}

// Merge multiple sources
inline CancellationSource CancellationSource::Merge(
    std::initializer_list<CancellationSource> sources) {
  auto merged = std::make_shared<CancellationState>();
  merged->signal = std::make_shared<boost::asio::cancellation_signal>();
  for (const auto& src : sources) {
    if (src.state_ && src.state_->signal) {
      src.state_->signal->slot().assign(
          [merged](auto type) { merged->signal->emit(type); });
    }
  }
  return CancellationSource{merged};
}

// Token combinators
inline CancellationToken CancellationToken::Or(const CancellationToken& other) const {
  if (!state_) return other;
  if (!other.state_) return *this;

  auto merged = std::make_shared<CancellationState>();
  merged->signal = std::make_shared<boost::asio::cancellation_signal>();
  state_->signal->slot().assign(
      [merged](auto type) { merged->signal->emit(type); });
  other.state_->signal->slot().assign(
      [merged](auto type) { merged->signal->emit(type); });
  return CancellationToken{merged};
}

inline CancellationToken CancellationToken::After(
    std::chrono::steady_clock::duration duration, boost::asio::io_context& ioc) {
  auto state = std::make_shared<CancellationState>();
  state->signal = std::make_shared<boost::asio::cancellation_signal>();
  auto timer = std::make_shared<boost::asio::steady_timer>(ioc, duration);
  timer->async_wait([state](const boost::system::error_code& ec) {
    if (!ec) {
      state->cancelled.store(true, std::memory_order_release);
      state->signal->emit(boost::asio::cancellation_type::all);
    }
  });
  return CancellationToken{state};
}

inline CancellationToken CancellationToken::At(
    std::chrono::steady_clock::time_point deadline, boost::asio::io_context& ioc) {
  auto now = std::chrono::steady_clock::now();
  if (deadline <= now) {
    auto state = std::make_shared<CancellationState>();
    state->cancelled.store(true, std::memory_order_release);
    state->signal = std::make_shared<boost::asio::cancellation_signal>();
    state->signal->emit(boost::asio::cancellation_type::all);
    return CancellationToken{state};
  }
  return After(deadline - now, ioc);
}

}  // namespace pu
