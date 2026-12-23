// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <string_view>

namespace pu::core {

// Decodes a Base64 string (standard alphabet, ignores whitespace and '=' padding).
std::string Base64Decode(std::string_view text);

// Wraps raw 16-bit mono PCM into a WAV container at `rate` Hz.
std::string WavFor(const std::string& pcm, int rate);

}  // namespace pu::core
