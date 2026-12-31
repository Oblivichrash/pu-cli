// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/cost.hpp"

// What a message carries and what a turn cost. `llm` builds these while it
// talks to a provider, `products` inspects them while it refuses unsupported
// capabilities, and `session` persists them, so the shapes sit in `core`.

namespace pu {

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
  std::optional<Cost> cost;
};

std::string JoinedText(const std::vector<ContentBlock>& blocks);

bool HasAttachment(const std::vector<ContentBlock>& blocks);

}  // namespace pu
