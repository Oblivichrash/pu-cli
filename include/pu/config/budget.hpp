// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>

namespace pu::config {

// How much tool output and how many payloads one agent's pager holds. agents.json
// carries it; the pager enforces it.
struct Budget {
  std::size_t page_lines = 80;
  std::size_t max_lines = 400;
  std::size_t page_bytes = 16384;
  std::size_t capture_bytes = 262144;
  std::size_t retain_bytes = 4u << 20;
  std::size_t retain_buffers = 8;
  std::size_t retain_payload_bytes = 20u << 20;
  std::size_t max_image_bytes = 5u << 20;
  std::size_t max_audio_bytes = 32u << 20;
  std::size_t max_payload_bytes = 5u << 20;
};

}  // namespace pu::config
