// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/content.hpp"

#include <sstream>

namespace pu {

void CostTally::Add(const Cost& cost) {
  // A price that names no unit cannot be added to one that does, and no layer invents a
  // unit for it: the product names the unit or there is no price to count.
  if (cost.unit.empty()) return;
  by_unit_[cost.unit] += cost.amount;
}

void CostTally::Add(const CostTally& other) {
  for (const auto& [unit, amount] : other.by_unit_) by_unit_[unit] += amount;
}

void TokenUsage::Add(const TokenUsage& other) {
  prompt_tokens += other.prompt_tokens;
  completion_tokens += other.completion_tokens;
  total_tokens += other.total_tokens;
  cached_tokens += other.cached_tokens;
  if (other.reasoning_tokens) {
    reasoning_tokens = reasoning_tokens.value_or(0) + *other.reasoning_tokens;
  }
  cost.Add(other.cost);
}

std::string FormatCost(const CostTally& cost) {
  std::ostringstream out;
  bool first = true;
  for (const auto& [unit, amount] : cost.ByUnit()) {
    if (!first) out << ", ";
    first = false;
    out << amount << " " << unit;
  }
  return out.str();
}

const char* BlockKindName(BlockKind kind) {
  switch (kind) {
    case BlockKind::kText:
      return kTextBlockName;
    case BlockKind::kImage:
      return kImageBlockName;
    case BlockKind::kFile:
      return kFileBlockName;
  }
  return kTextBlockName;
}

BlockKind BlockKindFromName(std::string_view name) {
  if (name == kImageBlockName) return BlockKind::kImage;
  if (name == kFileBlockName) return BlockKind::kFile;
  return BlockKind::kText;
}

std::string JoinedText(const std::vector<ContentBlock>& blocks) {
  std::string out;
  for (const ContentBlock& block : blocks) {
    if (!block.IsText()) continue;
    if (!out.empty()) out.push_back('\n');
    out += block.text;
  }
  return out;
}

bool HasAttachment(const std::vector<ContentBlock>& blocks) {
  for (const ContentBlock& block : blocks) {
    if (!block.IsText()) return true;
  }
  return false;
}

}  // namespace pu
