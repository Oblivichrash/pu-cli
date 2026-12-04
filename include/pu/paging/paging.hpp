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
#include "pu/paging/origin.hpp"

namespace pu::paging {

// What a session will spend on keeping output: lines per page, bytes per command, and
// how many commands stay readable. One struct, one owner — the pager — so a tool cannot
// be asked for a page size the store it writes to does not agree with.
struct Budget {
  // 80 lines: about two screens of scrollback. The reasoning, and the byte bound that
  // accompanies it, are in docs/paging.md#a-page-is-sized-like-a-terminal-window.
  std::size_t page_lines = 80;
  std::size_t max_lines = 400;
  // 16 KiB per page. A line count alone is not a size; see the same section.
  std::size_t page_bytes = 16384;
  // 256 KiB per command. Deliberately larger than a page: `at: "head"` keeps the head, so a
  // capture small enough to matter would make one command readable from one end and truncated
  // from the other. Revisit only if the anchor stops following the kept end.
  std::size_t capture_bytes = 262144;
  std::size_t retain_bytes = 4u << 20;
  std::size_t retain_buffers = 8;
  // 20 MiB of attached payloads, kept apart from the command output above: a picture and a log
  // are retained for different reasons, and one shared bound would let a screenshot evict the
  // command a model is still reading. A payload over its own bound is refused rather than
  // stored, because a block the provider will not accept is a turn that fails one round later.
  std::size_t retain_payload_bytes = 20u << 20;
  // One bound per medium, because the two differ by an order of magnitude and a single number
  // serving both would have to be chosen for the larger: 5 MiB is a generous picture and two
  // and a half minutes of 16 kHz mono speech. These bound what is kept, not what a model is
  // asked to read -- the second is a token count and only the provider can say it.
  std::size_t max_image_bytes = 5u << 20;
  std::size_t max_audio_bytes = 32u << 20;
  // Anything a reader does not know to be a picture or a recording. The bound that names no
  // medium is the one a file falls back to, so it is stated once rather than guessed per type.
  std::size_t max_payload_bytes = 5u << 20;
};

// A place in one command's output: the buffer, and the 0-based line within it.
struct Cursor {
  std::string buffer;
  std::size_t line = 0;

  std::string ToString() const;  // <buffer>:<line>
  static std::optional<Cursor> Parse(std::string_view text);
};

// The buffer name a cursor carries when it was written as a bare line number. A caller that
// knows which run it means resolves it before reading; one that does not gets the newest
// run, which is the only one a model that just saw a truncated result can mean.
inline constexpr std::string_view kNewestBuffer = "*";

// Where a read starts. `head` and `tail` name a first look, and therefore a fresh run;
// `at` names a page of a run already stored. One value in place of a view flag, a
// cursor, and a rule about which of the two wins.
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

// One command's output: kept whole, indexed by line, immutable once stored.
class Buffer {
 public:
  Buffer(std::string id, std::string source, core::Verdict verdict, std::string text,
         core::Extent extent, std::size_t rank = 0);

  const std::string& id() const { return id_; }
  const std::string& source() const { return source_; }
  const core::Verdict& verdict() const { return verdict_; }
  const core::Extent& extent() const { return extent_; }
  // The run's place in the order runs were started. Only ranks from one chain of runs compare,
  // which is why a pager opening a transcript continues its numbering instead of restarting;
  // 0 means the run names no order, and then no page supersedes any.
  std::size_t rank() const { return rank_; }

  std::size_t lines() const { return line_starts_.size(); }
  std::size_t bytes() const { return text_.size(); }
  std::string_view line(std::size_t index) const;

  // Set for a buffer stored by `Attach` rather than by `Store`: bytes a message carries. A
  // payload has no lines, no page and no cursor, so anything that pages reads `IsPayload()`
  // first rather than finding out by reading an empty line index.
  bool IsPayload() const { return payload_; }
  const std::string& media_type() const { return media_type_; }
  const std::string& name() const { return name_; }
  // The bytes as they were stored. `text` stays the same buffer so one type carries both; a
  // payload's `text` is not text and must not be handed to anything that reads lines.
  const std::string& payload() const { return text_; }

  // Set once by `Pager::Attach`, which is the only thing that makes one. A second constructor
  // would let a caller store bytes with no media type, and the media type is the half of an
  // attachment a provider needs.
  void SetPayload(std::string media_type, std::string name) {
    payload_ = true;
    media_type_ = std::move(media_type);
    name_ = std::move(name);
  }

  // Drops the line index the constructor built. Called with `SetPayload`, by `Pager::Attach`
  // alone: bytes a message carries have no lines, and an index over them is a page writer's
  // invitation to read a picture as text.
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

// A contiguous run of a buffer's lines, numbered against the command that printed them
// and carrying the cursor that reaches either neighbour.
struct Page {
  std::string text;
  std::size_t first = 0;  // 1-based against the command's whole output; 0 when empty
  std::size_t last = 0;
  std::optional<Cursor> earlier;
  std::optional<Cursor> later;
};

// The lines `lines` from `anchor` began at, stopping early when the result would exceed
// `max_bytes`. A page is bounded twice because lines and bytes do not track each other: an
// ordinary page of logs is decided by the line count, and a page of one enormous line is
// decided by the byte count. `max_bytes` of 0 removes the byte bound.
Page Read(const Buffer& buffer, const Anchor& anchor, std::size_t lines,
          std::size_t max_bytes = 0);

// Lines of a buffer containing `needle`, with `context` lines either side. Every match is
// reported as a line number of the command's own output, so a hit can be followed up with
// `at=<line>`. The search is over the text that was kept: a line that was truncated away
// cannot be found, and the caller is told how many matches it did not show. A substring
// search rather than a regex, so that a model which wants a pattern runs `grep` itself.
struct Matches {
  std::string text;           // the matching lines, each with its context, ready to return
  std::size_t count = 0;      // matches found in the kept text
  std::size_t shown = 0;      // matches whose context fitted in the budget
  bool truncated = false;     // matches existed that are not in `text`
};

Matches Search(const Buffer& buffer, std::string_view needle, std::size_t context,
               std::size_t max_lines);

// A page's protocol form: the three scopes a result carries beside its text. `OriginOf` in
// origin.hpp reads the origin back out of it, and `SupersededReceipt` rewrites it, so the
// writer and the readers stay in one module even though the struct they share is in a header
// the session can include without the store.
boost::json::object Envelope(const Buffer& buffer, const Page& page);

// A page of an older run: the verdict and the window stay, the text goes, and the run
// that replaced it is named so the model can ask for this one back by its cursor.
std::string SupersededReceipt(std::string_view receipt, std::string_view superseded_by);

// A result compressed one tier further: what the command was, where it ran, whether it worked
// and how much came out -- and nothing a caller could page back through. The window, the text
// and the cursors go; the command, exit code, counts, buffer id and `error` stay, because a
// verdict the model cannot read is one it walks into again.
//
// Not a page: `OriginOf` returns nothing for it, so nothing downstream offers to page into one.
// A receipt that is not JSON at all is returned unchanged.
std::string TombstonedReceipt(std::string_view receipt);

// The source id a question's runs are grouped under, derived from the key rather than counted.
// Public because the id is a fact about a question and not about the store: a delegated answer
// carries the same kind of origin and is never written into a pager, so whoever writes it down
// has to be able to reach the same id.
std::string SourceIdFor(std::string_view key);

// The buffers a session can still read. A page in flight holds its buffer through the
// shared_ptr, so eviction never pulls the text out from under it.
class Pager {
 public:
  explicit Pager(Budget budget = {});

  // A copy, because the store may be re-budgeted between two calls; the caller keeps
  // the value it was given rather than a reference into the mutex.
  Budget budget() const;
  void SetBudget(Budget budget);

  // Ranks compare against each other, so a pager opening a transcript continues the order it
  // finds there rather than starting over: `last_rank` is the highest rank in that transcript,
  // and the next stored run takes the one after it. Without this, a run made after a restart
  // would rank below every page the transcript already carries and supersession would stop
  // firing.
  void ContinueRankingFrom(std::size_t last_rank);

  // A run's output and its verdict, stored under the question it answered. Two runs of
  // one question share a source id and keep separate buffer ids; the source is derived from
  // the key rather than counted, so a resumed transcript still reads a question as itself.
  // The buffer id names the run *and this pager*, so a cursor written elsewhere — by an
  // earlier process — finds nothing instead of finding a namesake.
  std::shared_ptr<const Buffer> Store(core::Captured captured, core::Verdict verdict,
                                      std::string source_key = {});
  std::shared_ptr<const Buffer> Find(std::string_view id) const;

  // The run stored most recently, or nothing when none is left. This is what a bare line
  // number means: a model that just read a truncated result has one run in mind, and it is
  // this one. Resolving it here rather than in the tool keeps the "newest" rule beside the
  // eviction that defines it.
  std::shared_ptr<const Buffer> Newest() const;

  // A run that has no window to page: a delegated answer rather than a command's output. It is
  // stored like any other run -- it takes a rank, and the text stays readable -- and it keeps
  // the source its key derives, which is what makes two answers to one question two runs of one
  // source. It cannot be found by a cursor, because no cursor names it; what it buys is the
  // rank, and the rank is what supersedes the older answer. `source_key` must not be empty.
  std::shared_ptr<const Buffer> Record(std::string text, core::Verdict verdict,
                                       std::string source_key);

  // Bytes a message carries rather than text a command printed: an image, a file. Stored under
  // its own retention so a screenshot cannot evict the log a model is reading, and found by id
  // only -- there is no line index and no cursor, because nothing pages through a picture.
  //
  // The id is all a message keeps. `session.json` names it, and the transcript on disk stays a
  // description of the conversation rather than a copy of everything in it.
  //
  // Returns nothing when the bytes are larger than the bound that medium is held to: the caller
  // refuses the attachment rather than storing something no provider will take.
  std::shared_ptr<const Buffer> Attach(const std::string& bytes, std::string media_type,
                                       std::string name);
  std::shared_ptr<const Buffer> FindPayload(std::string_view id) const;

  // The largest payload this store will keep for a medium. One question with one home: a caller
  // that checks a size before handing it over -- a route that would rather answer 413 than
  // build a body it must discard -- asks here instead of repeating the rule. The media type
  // decides, because a recording and a screenshot differ by an order of magnitude and a single
  // number serving both would have to be chosen for the larger. Anything unrecognised is held
  // to `max_payload_bytes`, which is the bound that names no medium.
  std::size_t PayloadBound(std::string_view media_type) const;

 private:
  mutable std::mutex mutex_;
  std::vector<std::shared_ptr<const Buffer>> buffers_;  // oldest first
  std::size_t retained_bytes_ = 0;
  // Attached payloads, kept apart from the command output above: their own bound, their own
  // eviction, and never handed to `Newest()` -- a picture is not the run a bare line number
  // means.
  std::vector<std::shared_ptr<const Buffer>> payloads_;  // oldest first
  std::size_t retained_payload_bytes_ = 0;
  Budget budget_;
  // Four hex digits, one per pager: the part of an id that keeps two processes' first run
  // from wearing one name.
  std::string generation_;
  std::size_t next_ordinal_ = 1;
  std::size_t next_rank_ = 1;
};

}  // namespace pu::paging
