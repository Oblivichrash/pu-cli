// SPDX-License-Identifier: GPL-3.0-only

#include "pu/core/cancellation.hpp"

#include <boost/asio/cancellation_signal.hpp>

namespace pu {

// The one place the Asio type is named. Everything that reaches a turn's stop
// token includes this header instead, so Boost.Asio stays behind the private
// include path.
class CancellationSignal : public boost::asio::cancellation_signal {};

CancellationSource::CancellationSource() : state_(std::make_shared<CancellationState>()) {
  state_->signal = std::make_shared<CancellationSignal>();
}

void CancellationSource::Request() {
  if (!state_ || state_->cancelled.exchange(true, std::memory_order_acq_rel)) return;
  if (state_->signal) state_->signal->emit(boost::asio::cancellation_type::all);
}

void CancellationSource::Reset() {
  state_ = std::make_shared<CancellationState>();
  state_->signal = std::make_shared<CancellationSignal>();
}

CancellationSource MakeCancellationSource() {
  auto state = std::make_shared<CancellationState>();
  state->signal = std::make_shared<CancellationSignal>();
  return CancellationSource{std::move(state)};
}

}  // namespace pu
