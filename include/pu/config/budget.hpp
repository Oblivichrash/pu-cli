// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <optional>

namespace pu::config {

// How much tool output and how many payloads one agent's pager holds. agents.json
// carries it; the pager enforces it.
struct Budget {
  std::optional<std::size_t> page_lines;
  std::optional<std::size_t> max_lines;
  std::optional<std::size_t> page_bytes;
  std::optional<std::size_t> capture_bytes;
  std::optional<std::size_t> retain_bytes;
  std::optional<std::size_t> retain_buffers;
  std::optional<std::size_t> retain_payload_bytes;
  std::optional<std::size_t> max_image_bytes;
  std::optional<std::size_t> max_audio_bytes;
  std::optional<std::size_t> max_payload_bytes;
};

}  // namespace pu::config
