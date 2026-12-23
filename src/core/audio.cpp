// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/audio.hpp"

#include <cstddef>
#include <cstdint>

namespace pu::core {

std::string Base64Decode(std::string_view text) {
  static const std::string digits =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  int acc = 0;
  int bits = 0;
  for (const char c : text) {
    if (c == '=' || c == '\n' || c == '\r') continue;
    const auto pos = digits.find(c);
    if (pos == std::string::npos) continue;
    acc = (acc << 6) | static_cast<int>(pos);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<char>((acc >> bits) & 0xFF));
    }
  }
  return out;
}

std::string WavFor(const std::string& pcm, int rate) {
  const std::size_t data_size = pcm.size();
  const std::uint32_t byte_rate = static_cast<std::uint32_t>(rate) * 2u;
  const std::uint16_t block_align = 2u;
  const std::uint16_t bits_per_sample = 16u;
  std::string wav;
  wav.reserve(44 + data_size);
  wav += "RIFF";
  {
    const std::uint32_t v = static_cast<std::uint32_t>(36 + data_size);
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  wav += "WAVE";
  wav += "fmt ";
  {
    const std::uint32_t v = 16;
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  {
    const std::uint16_t v = 1;  // PCM
    wav.append(reinterpret_cast<const char*>(&v), 2);
  }
  {
    const std::uint16_t v = 1;  // mono
    wav.append(reinterpret_cast<const char*>(&v), 2);
  }
  {
    const std::uint32_t v = static_cast<std::uint32_t>(rate);
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  {
    const std::uint32_t v = byte_rate;
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  {
    wav.append(reinterpret_cast<const char*>(&block_align), 2);
  }
  {
    wav.append(reinterpret_cast<const char*>(&bits_per_sample), 2);
  }
  wav += "data";
  {
    const std::uint32_t v = static_cast<std::uint32_t>(data_size);
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  wav.append(pcm);
  return wav;
}

}  // namespace pu::core
