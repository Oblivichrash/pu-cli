// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/json.hpp>

#include "pu/core/process.hpp"

namespace pu::paging {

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

struct Cursor {
  std::string buffer;
  std::size_t line = 0;

  std::string ToString() const;  // <buffer>:<line>
  static std::optional<Cursor> Parse(std::string_view text);
};

inline constexpr std::string_view kNewestBuffer = "*";

class Anchor {
 public:
  static Anchor Head() { return Anchor{Kind::kHead, {}}; }
  static Anchor Tail() { return Anchor{Kind::kTail, {}}; }
  static Anchor At(Cursor cursor) { return Anchor{Kind::kCursor, std::move(cursor)}; }
  static std::optional<Anchor> Parse(std::string_view text);

  bool from_end() const { return kind_ == Kind::kTail; }
  bool is_cursor() const { return kind_ == Kind::kCursor; }
  const Cursor& cursor() const { return cursor_; }

 private:
  enum class Kind { kHead, kTail, kCursor };
  Anchor(Kind kind, Cursor cursor) : kind_(kind), cursor_(std::move(cursor)) {}

  Kind kind_ = Kind::kHead;
  Cursor cursor_;
};

class Buffer {
 public:
  Buffer(std::string id, std::string source, core::Verdict verdict, std::string text,
         core::Extent extent, std::size_t rank = 0);

  const std::string& id() const { return id_; }
  const std::string& source() const { return source_; }
  const core::Verdict& verdict() const { return verdict_; }
  const core::Extent& extent() const { return extent_; }
  std::size_t rank() const { return rank_; }

  std::size_t lines() const { return line_starts_.size(); }
  std::size_t bytes() const { return text_.size(); }
  std::string_view line(std::size_t index) const;

  bool IsPayload() const { return payload_; }
  const std::string& media_type() const { return media_type_; }
  const std::string& name() const { return name_; }
  const std::string& payload() const { return text_; }

  void SetPayload(std::string media_type, std::string name) {
    payload_ = true;
    media_type_ = std::move(media_type);
    name_ = std::move(name);
  }

  void ClearLineIndex();

 private:
  bool payload_ = false;
  std::string media_type_;
  std::string name_;

  std::string id_;
  std::string source_;
  core::Verdict verdict_;
  std::string text_;
  core::Extent extent_;
  std::size_t rank_ = 0;
  std::vector<std::size_t> line_starts_;
};

struct Page {
  std::string text;
  std::size_t first = 0;  // 1-based against the command's whole output; 0 when empty
  std::size_t last = 0;
  std::optional<Cursor> earlier;
  std::optional<Cursor> later;
};

Page Read(const Buffer& buffer, const Anchor& anchor, std::size_t lines,
          std::size_t max_bytes = 0);

struct Matches {
  std::string text;           // the matching lines, each with its context, ready to return
  std::size_t count = 0;      // matches found in the kept text
  std::size_t shown = 0;      // matches whose context fitted in the budget
  bool truncated = false;     // matches existed that are not in `text`
};

Matches Search(const Buffer& buffer, std::string_view needle, std::size_t context,
               std::size_t max_lines);

boost::json::object Envelope(const Buffer& buffer, const Page& page);

std::string SupersededReceipt(std::string_view receipt, std::string_view superseded_by);

std::string TombstonedReceipt(std::string_view receipt);

std::string SourceIdFor(std::string_view key);

struct Origin {
  std::string source;
  std::string buffer;
  std::size_t rank = 0;
};

std::optional<Origin> OriginOf(std::string_view receipt);

boost::json::value OriginToJson(const Origin& origin);
std::optional<Origin> OriginFromJson(const boost::json::value& value);

class Pager {
 public:
  explicit Pager(Budget budget = {});

  Budget budget() const;
  void SetBudget(Budget budget);

  void ContinueRankingFrom(std::size_t last_rank);

  std::shared_ptr<const Buffer> Store(core::Captured captured, core::Verdict verdict,
                                      std::string source_key = {});
  std::shared_ptr<const Buffer> Find(std::string_view id) const;

  std::shared_ptr<const Buffer> Newest() const;

  std::shared_ptr<const Buffer> Record(std::string text, core::Verdict verdict,
                                       std::string source_key);

  std::shared_ptr<const Buffer> Attach(const std::string& bytes, std::string media_type,
                                       std::string name);
  std::shared_ptr<const Buffer> FindPayload(std::string_view id) const;

  std::size_t PayloadBound(std::string_view media_type) const;

 private:
  mutable std::mutex mutex_;
  std::vector<std::shared_ptr<const Buffer>> buffers_;  // oldest first
  std::size_t retained_bytes_ = 0;
  std::vector<std::shared_ptr<const Buffer>> payloads_;  // oldest first
  std::size_t retained_payload_bytes_ = 0;
  Budget budget_;
  std::string generation_;
  std::size_t next_ordinal_ = 1;
  std::size_t next_rank_ = 1;
};

}  // namespace pu::paging
