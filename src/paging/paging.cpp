// SPDX-License-Identifier: GPL-3.0-only
#include "pu/paging/paging.hpp"

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <random>
#include <utility>

#include "pu/core/json.hpp"

namespace pu::paging {

namespace {

// A trailing '\n' ends the last line rather than starting an empty one, which is what a
// terminal does with `printf 'a\n'`.
std::vector<std::size_t> IndexLines(std::string_view text) {
  std::vector<std::size_t> starts{0};
  for (std::size_t i = 0; i + 1 < text.size(); ++i) {
    if (text[i] == '\n') starts.push_back(i + 1);
  }
  if (text.empty()) starts.clear();
  return starts;
}

// The mark of one pager, four hex digits. Without it a cursor from another process would find
// whatever this process stored first instead of nothing, and "nothing" is the answer the tool
// can defend.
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

// A page that names no order is never superseded, and one written before `rank` was a field
// of its own names none: keeping a page too long costs tokens, while calling the wrong page
// the older one loses it.
std::size_t RankIn(const boost::json::value& object) {
  if (!object.is_object()) return 0;
  const boost::json::object& fields = object.as_object();
  const auto order = fields.find("rank");
  if (order == fields.end()) return 0;
  const boost::json::value& value = order->value();
  if (value.is_uint64()) return static_cast<std::size_t>(value.as_uint64());
  if (value.is_int64() && value.as_int64() > 0) {
    return static_cast<std::size_t>(value.as_int64());
  }
  return 0;
}

}  // namespace

// A question's id, computed from the question rather than counted: a counter restarts with the
// process, and a resumed transcript would read the new `s1` as the old one. FNV-1a over the key.
//
// Public because a delegated answer carries the same kind of origin and is never written to a
// pager, so its source has to be derivable by whoever writes it down.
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

// A bare number is a line of the newest run, not a cursor: the buffer a cursor names is a
// thing the model never chose and cannot reason about, and requiring it taught the model a
// vocabulary that only exists inside this process. A run names no buffer here, so `ReadAt`
// resolves `kNewestBuffer` to whatever is stored now.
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
  // A cursor first: it carries its own buffer, so it answers without the newest-run rule.
  if (auto cursor = Cursor::Parse(text)) return At(std::move(*cursor));
  // A bare line number is sent as 1-based, the way a line is printed by `grep -n` and by
  // the page's own `first`/`last`, and is stored 0-based like every other cursor.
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

  // A page is bounded by bytes as well as lines, because the two are not proportional. The bound
  // is applied by walking back from the line count rather than by refusing the page.
  if (max_bytes > 0) {
    std::size_t bytes = 0;
    std::size_t fitting = start;
    while (fitting < end) {
      const std::size_t width = buffer.line(fitting).size() + 1;
      // A single line wider than a whole page is still shown: one line is the smallest thing
      // a page can be, and a model that gets nothing cannot tell that from an empty result.
      if (bytes + width > max_bytes && fitting > start) break;
      bytes += width;
      ++fitting;
    }
    end = fitting;
  }

  // A page names lines of the command, not of the buffer, so a page of a kept end still
  // says where it sits in the output that was too large to keep.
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

    // Context is emitted once per match and shared between two matches that overlap, which is
    // what `grep -C` shows and what keeps a wall of repeats out of the transcript.
    const std::size_t first = i >= context ? i - context : 0;
    const std::size_t last = std::min(total - 1, i + context);
    for (std::size_t line = first; line <= last; ++line) {
      if (have_shown && line <= last_shown) continue;
      if (result.shown >= max_lines) {
        result.truncated = true;
        return result;
      }
      // Prefixed with the command's own line number, so the model can ask for more of it by
      // name rather than by counting from the top of the page.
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

  // A result says three things a model needs and nothing about this process: which lines it is
  // looking at, how much of the command's output survived, and how to see more. The `buffer`
  // block is the fourth and is not for the model: `OriginOf` reads it to know whether a newer
  // run replaced this one, so it cannot be dropped without silently disabling supersession.
  const std::size_t printed = extent.lines;
  const std::size_t kept = extent.retained;
  const std::size_t dropped = printed > kept ? printed - kept : 0;
  return boost::json::object{
      {"lines",
       boost::json::object{
           {"first", page.first},
           {"last", page.last},
           {"of", printed},
       }},
      // Named `stored` and not `output`: a tool result already has an `output` field and the
      // envelope's keys are merged over it.
      //
      // Both counts are given because a line is not a fixed size, and `kept_bytes` is what the
      // buffer holds rather than what this page showed.
      {"stored",
       boost::json::object{
           {"printed", printed},
           {"kept", kept},
           {"dropped", dropped},
           {"printed_bytes", extent.bytes},
           {"kept_bytes", buffer.bytes()},
           // Which part of the command's output the kept lines are. Naming it is what turns
           // `dropped` into a decision: dropped from the start means `grep` will not find a
           // line that was never kept.
           {"kept_from", extent.from_end ? "the end" : "the start"},
       }},
      // More of this run is readable without running anything. Absent when the whole output
      // is already in hand, so a model that has everything is never told to go looking.
      {"read_more",
       dropped == 0 ? boost::json::value{}
                    : boost::json::value{boost::json::object{
                          {"how", "call execute_bash again with at=<line number>, or "
                                  "with query=<text> to find the lines containing it"},
                          {"covered", boost::json::object{{"first", 0}, {"last", kept}}},
                      }}},
      {"buffer",
       boost::json::object{
           {"id", buffer.id()},
           {"source", buffer.source()},
           {"rank", buffer.rank()},
       }},
  };
}

std::optional<Origin> OriginOf(std::string_view receipt) {
  if (receipt.empty() || receipt.front() != '{') return std::nullopt;
  try {
    const boost::json::value parsed = boost::json::parse(receipt);
    if (!parsed.is_object()) return std::nullopt;
    const boost::json::object& result = parsed.as_object();
    const auto held = result.find("buffer");
    if (held == result.end() || !held->value().is_object()) return std::nullopt;
    const boost::json::object& fields = held->value().as_object();

    const auto source = fields.find("source");
    const auto buffer = fields.find("id");
    if (source == fields.end() || buffer == fields.end()) return std::nullopt;
    if (!source->value().is_string() || !buffer->value().is_string()) return std::nullopt;

    Origin origin{std::string(source->value().as_string()),
                  std::string(buffer->value().as_string()), 0};
    if (origin.source.empty() || origin.buffer.empty()) return std::nullopt;
    origin.rank = RankIn(held->value());
    return origin;
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

boost::json::value OriginToJson(const Origin& origin) {
  return boost::json::value{
      {"source", origin.source},
      {"buffer", origin.buffer},
      {"rank", origin.rank},
  };
}

std::optional<Origin> OriginFromJson(const boost::json::value& value) {
  if (!value.is_object()) return std::nullopt;

  Origin origin;
  origin.source = json::ValueOrDefault<std::string>(value, "source", "");
  origin.buffer = json::ValueOrDefault<std::string>(value, "buffer", "");
  if (origin.source.empty() || origin.buffer.empty()) return std::nullopt;
  origin.rank = RankIn(value);
  return origin;
}

std::string SupersededReceipt(std::string_view receipt, std::string_view superseded_by) {
  boost::json::value parsed = boost::json::parse(receipt);
  boost::json::object& result = parsed.as_object();
  result["output"] = "";
  result["superseded_by"] = superseded_by;
  return boost::json::serialize(parsed);
}

std::string TombstonedReceipt(std::string_view receipt) {
  // Not an envelope: a refusal, a plain string, an empty body. There is no verdict inside to
  // lift out, and inventing one would put a success the call never had in front of the model.
  if (receipt.empty() || receipt.front() != '{') return std::string(receipt);

  boost::json::value parsed;
  try {
    parsed = boost::json::parse(receipt);
  } catch (const std::exception&) {
    return std::string(receipt);
  }
  if (!parsed.is_object()) return std::string(receipt);
  const boost::json::object& held = parsed.as_object();

  // Rebuilt field by field rather than copied and pruned: a caller's `extra` fields are not
  // known here, and an allow-list is the only way a future field is not re-shipped every turn.
  boost::json::object tombstone;
  const auto lift = [&held, &tombstone](std::string_view key) {
    const auto found = held.find(key);
    if (found != held.end()) tombstone[key] = found->value();
  };
  // What happened.
  lift("success");
  lift("blocked");
  lift("error");
  lift("exit_code");
  lift("refusal");
  // Which run it was, and how much of it there was. `id` and `source` are the pair that keeps
  // this result attributable across turns; the counts say how much is not being shown.
  if (const auto buffer = held.find("buffer"); buffer != held.end() && buffer->value().is_object()) {
    tombstone["buffer"] = json::Keep(buffer->value().as_object(), {"id", "source"});
  }
  // How much came out. `stored` is the current name; a receipt written by a build that sent
  // `extent` still carries that, so both are lifted and either one survives.
  for (const std::string_view key : {"stored", "extent"}) {
    const auto found = held.find(key);
    if (found != held.end() && found->value().is_object()) tombstone[key] = found->value();
  }
  // The command itself is the thing a model repeats, so it is carried in full even though it is
  // the biggest field here -- the one axis this function does not compress. A paged result keeps
  // it under `verdict` and a raw `execute_bash` result at the top, so both are lifted.
  if (const auto verdict = held.find("verdict"); verdict != held.end() && verdict->value().is_object()) {
    boost::json::object kept =
        json::Keep(verdict->value().as_object(), {"command", "cwd", "exit_code", "ok", "error", "stopped"});
    if (!kept.empty()) tombstone["verdict"] = std::move(kept);
  }
  lift("command");
  lift("cwd");

  // A conclusion is not a window. An answer with a `buffer` but nothing to page into is another
  // agent's run, which this conversation cannot read; compressing it would leave a receipt that
  // can only be re-asked, at the price of the whole delegated turn.
  const bool conclusion = tombstone.contains("buffer") && !tombstone.contains("lines") &&
                          !tombstone.contains("stored") && !tombstone.contains("extent");
  if (conclusion) return std::string(receipt);

  // What is gone, said plainly: a result that silently lost its body reads as a command that
  // printed nothing, and a model that believes that will run the command again.
  tombstone["elided"] = "tombstone";
  return boost::json::serialize(tombstone);
}

Pager::Pager(Budget budget) : budget_(budget), generation_(NewGeneration()) {}

Budget Pager::budget() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return budget_;
}

void Pager::SetBudget(Budget budget) {
  std::lock_guard<std::mutex> lock(mutex_);
  budget_ = budget;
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
  // The page just stored outlives the budget that would evict it: a command that printed
  // one huge line is still readable once.
  while (buffers_.size() > std::max<std::size_t>(1, budget_.retain_buffers) ||
         (retained_bytes_ > budget_.retain_bytes && buffers_.size() > 1)) {
    retained_bytes_ -= buffers_.front()->bytes();
    buffers_.erase(buffers_.begin());
  }
  return buffer;
}

std::shared_ptr<const Buffer> Pager::Find(std::string_view id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  // A bare line number names the newest run, and that is a rule about this store rather
  // than about the cursor, so it is resolved here where the ordering is known.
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

  // The extent is the answer's own: what it is, and all of it retained. There is no second
  // window onto it, so `retained == lines` and nothing downstream reads it as truncated.
  core::Extent extent;
  extent.lines = 1;
  extent.bytes = text.size();
  extent.retained = 1;

  auto buffer = std::make_shared<const Buffer>(id, std::move(source), std::move(verdict),
                                               std::move(text), extent, rank);
  // Kept outside the buffer list on purpose: that list is what eviction walks, and it is sized
  // by what a *command* retains, while an answer is the text the conversation is about.
  //
  // That is also why `Find` never returns one of these and why the projection must not elide the
  // `buffer` on an answer: a body that names no cursor is a conclusion, and dropping it costs the
  // whole delegated turn to buy back nothing.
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

// Which of the three bounds a medium is held to. A free function rather than a member because
// both the public question and the store that answers it by refusing need the same rule, and a
// second copy of it is a second place for a new medium to be forgotten.
std::size_t BoundFor(const Budget& budget, std::string_view media_type) {
  // The top-level type decides, not the subtype: `audio/wav` and `audio/mpeg` are both held to
  // the recording bound, and a medium this build has no special case for gets the general one.
  if (media_type.starts_with("image/")) return budget.max_image_bytes;
  if (media_type.starts_with("audio/") || media_type.starts_with("video/")) {
    return budget.max_audio_bytes;
  }
  return budget.max_payload_bytes;
}

}  // namespace

std::size_t Pager::PayloadBound(std::string_view media_type) const {
  std::lock_guard<std::mutex> lock(mutex_);
  return BoundFor(budget_, media_type);
}

std::shared_ptr<const Buffer> Pager::Attach(const std::string& bytes, std::string media_type,
                                            std::string name) {
  std::lock_guard<std::mutex> lock(mutex_);
  // Checked before anything is stored: a block over the bound is one every provider would
  // refuse, and a caller that finds out here can say so while it still has the file's name.
  // The bound is the medium's own, so a long recording is not refused for being longer than a
  // screenshot.
  if (bytes.size() > BoundFor(budget_, media_type)) return nullptr;

  const std::string id = "a" + generation_ + "-p" + std::to_string(next_ordinal_++);
  // A verdict no page reads: a payload succeeded by being stored. `extent` counts bytes and
  // claims one line, which is what a reader that only wants the size expects.
  core::Verdict verdict;
  verdict.ok = true;
  core::Extent extent;
  extent.lines = 0;
  extent.bytes = bytes.size();
  extent.retained = 0;

  // Built mutable, named, and only then frozen: a `const Buffer` cannot be told what it is, and
  // a constructor that took the media type would give a caller a way to store bytes with none.
  auto buffer =
      std::make_shared<Buffer>(id, std::string{}, std::move(verdict), bytes, extent, 0);
  buffer->SetPayload(std::move(media_type), std::move(name));
  // Bytes are not lines: a payload that kept an index built from its newlines would let a reader
  // that asked for a page get one, and a picture with three 0x0A bytes in it is not three lines.
  buffer->ClearLineIndex();
  std::shared_ptr<const Buffer> frozen = buffer;
  const std::size_t attached_bytes = frozen->bytes();
  payloads_.push_back(frozen);
  retained_payload_bytes_ += attached_bytes;

  // Oldest first, and only down to the payload bound: the command buffers are a separate pool
  // because a screenshot and a log are retained for different reasons.
  while (payloads_.size() > 1 && retained_payload_bytes_ > budget_.retain_payload_bytes) {
    retained_payload_bytes_ -= payloads_.front()->bytes();
    payloads_.erase(payloads_.begin());
  }
  return frozen;
}

}  // namespace pu::paging
