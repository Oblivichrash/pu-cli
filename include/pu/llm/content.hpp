// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <string>
#include <string_view>
#include <vector>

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

std::string JoinedText(const std::vector<ContentBlock>& blocks);

bool HasAttachment(const std::vector<ContentBlock>& blocks);

}  // namespace pu
