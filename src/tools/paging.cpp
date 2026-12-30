// SPDX-License-Identifier: GPL-3.0-only
#include "tools/paging.hpp"

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <random>
#include <utility>

#include "pu/core/json.hpp"

namespace pu::tools {

namespace {

std::vector<std::size_t> IndexLines(std::string_view text) {
  std::vector<std::size_t> starts{0};
  for (std::size_t i = 0; i + 1 < text.size(); ++i) {
    if (text[i] == '\n') starts.push_back(i + 1);
  }
  if (text.empty()) starts.clear();
  return starts;
}

std::string NewGeneration() {
  static std::mt19937 engine(std::random_device{}());
  static std::mutex guard;
  std::lock_guard<std::mutex> lock(guard);
  const unsigned value = static_cast<unsigned>(engine()) & 0xffffu;
  constexpr char kHex[] = "0123456789abcdef";
  std::string text;
  for (int shift = 12; shift >= 0; shift -= 4) text.push_back(kHex[(value >> shift) & 0xf]);
  return text;
}

}  // namespace

std::string SourceIdFor(std::string_view key) {
  std::uint64_t hash = 1469598103934665603ull;
  for (const char c : key) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ull;
  }
  constexpr char kHex[] = "0123456789abcdef";
  std::string id = "s";
  for (int shift = 28; shift >= 0; shift -= 4) id.push_back(kHex[(hash >> shift) & 0xf]);
  return id;
}

Buffer::Buffer(std::string id, std::string source, core::Verdict verdict, std::string text,
               core::Extent extent, std::size_t rank)
    : id_(std::move(id)),
      source_(std::move(source)),
      verdict_(std::move(verdict)),
      text_(std::move(text)),
      extent_(extent),
      rank_(rank),
      line_starts_(IndexLines(text_)) {}

void Buffer::ClearLineIndex() { line_starts_.clear(); }

std::string_view Buffer::line(std::size_t index) const {
  const std::size_t begin = line_starts_[index];
  const std::size_t end = index + 1 < line_starts_.size() ? line_starts_[index + 1] : text_.size();
  std::string_view line(text_.data() + begin, end - begin);
  if (!line.empty() && line.back() == '\n') line.remove_suffix(1);
  return line;
}

std::string Cursor::ToString() const { return buffer + ":" + std::to_string(line); }

std::optional<Cursor> Cursor::Parse(std::string_view text) {
  const std::size_t colon = text.rfind(':');
  if (colon == std::string_view::npos || colon == 0 || colon + 1 >= text.size()) {
    return std::nullopt;
  }
  std::string_view digits = text.substr(colon + 1);
  if (digits.size() > 12) return std::nullopt;

  std::size_t line = 0;
  for (const char c : digits) {
    if (c < '0' || c > '9') return std::nullopt;
    line = line * 10 + static_cast<std::size_t>(c - '0');
  }
  return Cursor{std::string(text.substr(0, colon)), line};
}

namespace {

std::optional<std::size_t> ParseLineNumber(std::string_view text) {
  if (text.empty() || text.size() > 12) return std::nullopt;
  std::size_t line = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return std::nullopt;
    line = line * 10 + static_cast<std::size_t>(c - '0');
  }
  return line;
}

}  // namespace

std::optional<Anchor> Anchor::Parse(std::string_view text) {
  if (text == "head") return Head();
  if (text == "tail") return Tail();
  if (auto cursor = Cursor::Parse(text)) return At(std::move(*cursor));
  if (auto line = ParseLineNumber(text)) {
    return At(Cursor{std::string(kNewestBuffer), *line > 0 ? *line - 1 : 0});
  }
  return std::nullopt;
}

Page Read(const Buffer& buffer, const Anchor& anchor, std::size_t lines,
          std::size_t max_bytes) {
  Page page;
  const std::size_t retained = buffer.lines();
  if (retained == 0 || lines == 0) return page;

  std::size_t start = 0;
  if (anchor.is_cursor()) {
    start = anchor.cursor().line;
  } else if (anchor.from_end() && retained > lines) {
    start = retained - lines;
  }
  if (start >= retained) return page;

  std::size_t end = std::min(retained, start + lines);

  if (max_bytes > 0) {
    std::size_t bytes = 0;
    std::size_t fitting = start;
    while (fitting < end) {
      const std::size_t width = buffer.line(fitting).size() + 1;
      if (bytes + width > max_bytes && fitting > start) {
        page.truncated = true;
        break;
      }
      bytes += width;
      ++fitting;
    }
    end = fitting;
  }

  const std::size_t skipped = buffer.extent().skipped();
  page.first = start + 1 + skipped;
  page.last = end + skipped;

  page.text.reserve((end - start) * 64);
  for (std::size_t i = start; i < end; ++i) {
    page.text.append(buffer.line(i));
    page.text.push_back('\n');
  }

  if (start > 0) page.earlier = Cursor{buffer.id(), start > lines ? start - lines : 0};
  if (end < retained) page.later = Cursor{buffer.id(), end};
  return page;
}

Matches Search(const Buffer& buffer, std::string_view needle, std::size_t context,
               std::size_t max_lines) {
  Matches result;
  const std::size_t total = buffer.lines();
  if (needle.empty() || total == 0 || max_lines == 0) return result;

  const std::size_t skipped = buffer.extent().skipped();
  std::size_t last_shown = 0;
  bool have_shown = false;

  for (std::size_t i = 0; i < total; ++i) {
    if (buffer.line(i).find(needle) == std::string_view::npos) continue;
    ++result.count;

    const std::size_t first = i >= context ? i - context : 0;
    const std::size_t last = std::min(total - 1, i + context);
    for (std::size_t line = first; line <= last; ++line) {
      if (have_shown && line <= last_shown) continue;
      if (result.shown >= max_lines) {
        result.truncated = true;
        return result;
      }
      result.text.append(std::to_string(line + 1 + skipped));
      result.text.push_back(':');
      result.text.append(buffer.line(line));
      result.text.push_back('\n');
      last_shown = line;
      have_shown = true;
    }
    ++result.shown;
  }
  return result;
}

boost::json::object Envelope(const Buffer& buffer, const Page& page) {
  const core::Extent& extent = buffer.extent();

  const std::size_t printed = extent.lines;
  const std::size_t kept = extent.retained;
  const std::size_t dropped = printed > kept ? printed - kept : 0;
  const std::size_t shown = page.first == 0 ? 0 : page.last - page.first + 1;
  const std::size_t remaining = shown < printed ? printed - page.last : 0;

  return boost::json::object{
      {"lines",
       boost::json::object{
           {"first", page.first},
           {"last", page.last},
           {"of", printed},
           {"remaining", remaining},
       }},
      {"stored",
       boost::json::object{
           {"printed", printed},
           {"kept", kept},
           {"dropped", dropped},
           {"printed_bytes", extent.bytes},
           {"kept_bytes", buffer.bytes()},
           {"kept_from", extent.from_end ? "the end" : "the start"},
       }},
      {"read_more",
       (dropped == 0 && remaining == 0) ? boost::json::value{}
                                        : json::ObjectValue(boost::json::object{
                                              {"how", "read the next page with at=<line number>, "
                                                      "or search with query=<text> to find the "
                                                      "lines containing it"},
                                              {"covered",
                                               boost::json::object{{"first", page.first},
                                                                   {"last", page.last}}},
                                              {"remaining_lines", remaining},
                                              {"truncated", page.truncated},
                                          })},
      {"buffer",
       boost::json::object{
           {"id", buffer.id()},
           {"source", buffer.source()},
           {"rank", buffer.rank()},
       }},
  };
}


Pager::Pager(PagerBudget budget, PayloadBudget payloads)
    : budget_(budget),
      payload_budget_(payloads),
      generation_(NewGeneration()) {}

PagerBudget Pager::budget() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return budget_;
}

PayloadBudget Pager::payload_budget() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return payload_budget_;
}

void Pager::SetBudget(PagerBudget budget) {
  std::lock_guard<std::mutex> lock(mutex_);
  budget_ = budget;
}

void Pager::SetPayloadBudget(PayloadBudget payloads) {
  std::lock_guard<std::mutex> lock(mutex_);
  payload_budget_ = payloads;
}

void Pager::ContinueRankingFrom(std::size_t last_rank) {
  std::lock_guard<std::mutex> lock(mutex_);
  next_rank_ = std::max(next_rank_, last_rank + 1);
}

std::shared_ptr<const Buffer> Pager::Store(core::Captured captured, core::Verdict verdict,
                                           std::string source_key) {
  std::lock_guard<std::mutex> lock(mutex_);
  const std::string id = "o" + generation_ + "-" + std::to_string(next_ordinal_++);
  const std::string source = source_key.empty() ? std::string{} : SourceIdFor(source_key);
  const std::size_t rank = next_rank_++;

  const std::size_t bytes = captured.text.size();
  auto buffer = std::make_shared<const Buffer>(id, std::move(source), std::move(verdict),
                                               std::move(captured.text), captured.extent, rank);

  buffers_.push_back(buffer);
  retained_bytes_ += bytes;
  while (buffers_.size() > std::max<std::size_t>(1, budget_.retain_buffers.value_or(8)) ||
         (retained_bytes_ > budget_.retain_bytes.value_or(4u << 20) && buffers_.size() > 1)) {
    retained_bytes_ -= buffers_.front()->bytes();
    buffers_.erase(buffers_.begin());
  }
  return buffer;
}

std::shared_ptr<const Buffer> Pager::Find(std::string_view id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (id == kNewestBuffer) return buffers_.empty() ? nullptr : buffers_.back();
  for (const auto& buffer : buffers_) {
    if (buffer->id() == id) return buffer;
  }
  return nullptr;
}

std::shared_ptr<const Buffer> Pager::Newest() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return buffers_.empty() ? nullptr : buffers_.back();
}

std::shared_ptr<const Buffer> Pager::Record(std::string text, core::Verdict verdict,
                                            std::string source_key) {
  std::lock_guard<std::mutex> lock(mutex_);
  const std::string id = "a" + generation_ + "-" + std::to_string(next_ordinal_++);
  const std::string source = source_key.empty() ? std::string{} : SourceIdFor(source_key);
  const std::size_t rank = next_rank_++;

  core::Extent extent;
  extent.lines = 1;
  extent.bytes = text.size();
  extent.retained = 1;

  auto buffer = std::make_shared<const Buffer>(id, std::move(source), std::move(verdict),
                                               std::move(text), extent, rank);
  return buffer;
}

std::shared_ptr<const Buffer> Pager::FindPayload(std::string_view id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& buffer : payloads_) {
    if (buffer->id() == id) return buffer;
  }
  return nullptr;
}

namespace {

std::size_t BoundFor(const PayloadBudget& budget, std::string_view media_type) {
  if (media_type.starts_with("image/")) return budget.max_image_bytes.value_or(5u << 20);
  if (media_type.starts_with("audio/") || media_type.starts_with("video/")) {
    return budget.max_audio_bytes.value_or(32u << 20);
  }
  return budget.max_payload_bytes.value_or(5u << 20);
}

}  // namespace

std::size_t Pager::PayloadBound(std::string_view media_type) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return BoundFor(payload_budget_, media_type);
}

std::shared_ptr<const Buffer> Pager::Attach(const std::string& bytes, std::string media_type,
                                            std::string name) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (bytes.size() > BoundFor(payload_budget_, media_type)) return nullptr;

  const std::string id = "a" + generation_ + "-p" + std::to_string(next_ordinal_++);
  core::Verdict verdict;
  verdict.ok = true;
  core::Extent extent;
  extent.lines = 0;
  extent.bytes = bytes.size();
  extent.retained = 0;

  auto buffer =
      std::make_shared<Buffer>(id, std::string{}, std::move(verdict), bytes, extent, 0);
  buffer->SetPayload(std::move(media_type), std::move(name));
  buffer->ClearLineIndex();
  std::shared_ptr<const Buffer> frozen = buffer;
  const std::size_t attached_bytes = frozen->bytes();
  payloads_.push_back(frozen);
  retained_payload_bytes_ += attached_bytes;

  while (payloads_.size() > 1 && retained_payload_bytes_ >
         payload_budget_.retain_payload_bytes.value_or(20u << 20)) {
    retained_payload_bytes_ -= payloads_.front()->bytes();
    payloads_.erase(payloads_.begin());
  }
  return frozen;
}

}  // namespace pu::tools
