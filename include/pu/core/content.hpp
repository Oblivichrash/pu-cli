// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

// What a message carries and what a turn cost. `llm` builds these while it
// talks to a provider, `products` inspects them while it refuses unsupported
// capabilities, and `session` persists them, so the shapes sit in `core`.

namespace pu {

struct Cost {
  double amount = 0.0;
  std::string unit;
};

// Prices summed across rounds, turns or a delegated child that need not share a unit.
// Each unit keeps its own subtotal: no layer converts a price
// (see docs/providers.md#usage-and-billing). A cost naming no unit is not a price and
// is not added.
class CostTally {
 public:
  void Add(const Cost& cost);
  void Add(const CostTally& other);

  bool Empty() const { return by_unit_.empty(); }
  const std::map<std::string, double>& ByUnit() const { return by_unit_; }

 private:
  std::map<std::string, double> by_unit_;
};

// The tally as one line of text: "0.05 credits, 0.10 usd". Empty when nothing was priced.
std::string FormatCost(const CostTally& cost);

enum class BlockKind {
  kText,
  kImage,
  kFile,
};

inline constexpr const char* kTextBlockName = "text";
inline constexpr const char* kImageBlockName = "image";
inline constexpr const char* kFileBlockName = "file";

const char* BlockKindName(BlockKind kind);
BlockKind BlockKindFromName(std::string_view name);

struct ContentBlock {
  BlockKind kind = BlockKind::kText;
  std::string text;        // kText: the words
  std::string data;
  std::string media_type;  // kImage/kFile: "image/png", "text/plain"
  std::string name;        // kFile: the file's own name, for a reader that shows one
  std::string source;      // the pager buffer holding the bytes; empty for inline text

  bool IsText() const { return kind == BlockKind::kText; }
  bool HasPayload() const { return !data.empty(); }
};

inline std::vector<ContentBlock> TextContent(std::string text) {
  return {ContentBlock{BlockKind::kText, std::move(text), {}, {}, {}, {}}};
}

struct TokenUsage {
  int prompt_tokens = 0;
  int completion_tokens = 0;
  int total_tokens = 0;
  int cached_tokens = 0;
  // The reasoning a product counts separately from the reply, where it reports one.
  std::optional<int> reasoning_tokens;
  CostTally cost;

  // What a second segment of the same turn spent: another round of the tool loop, or a
  // delegating tool's child. An unreported count adds nothing rather than zeroing what
  // is already there.
  void Add(const TokenUsage& other);
};

std::string JoinedText(const std::vector<ContentBlock>& blocks);

bool HasAttachment(const std::vector<ContentBlock>& blocks);

// A fresh random identifier per call. `session` stamps one on every message and
// `llm` on every content block, so neither module can own it.
namespace uuid {

inline std::string Generate() {
  static thread_local std::mt19937 generator(std::random_device{}());
  static thread_local std::uniform_int_distribution<int> nibble(0, 15);
  constexpr char kHex[] = "0123456789abcdef";

  std::string id(36, '-');
  for (std::size_t i = 0; i < id.size(); ++i) {
    if (i == 8 || i == 13 || i == 18 || i == 23) continue;
    id[i] = kHex[nibble(generator)];
  }
  id[14] = '4';
  id[19] = kHex[(nibble(generator) & 0x3) | 0x8];
  return id;
}

}  // namespace uuid

}  // namespace pu
