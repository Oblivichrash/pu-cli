// SPDX-License-Identifier: GPL-3.0-only
#include "pu/paging/paging.hpp"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace pu;
using namespace pu::paging;

namespace {

std::size_t CountLines(const std::string& text) {
  if (text.empty()) return 0;
  std::size_t lines = 0;
  for (const char c : text) {
    if (c == '\n') ++lines;
  }
  return text.back() == '\n' ? lines : lines + 1;
}

core::Extent ExtentOf(const std::string& text, std::optional<std::size_t> printed = std::nullopt,
                      bool from_end = false) {
  core::Extent extent;
  extent.bytes = text.size();
  extent.retained = CountLines(text);
  extent.lines = printed.value_or(extent.retained);
  extent.from_end = from_end;
  return extent;
}

core::Verdict VerdictOf(const std::string& command) {
  core::Verdict verdict;
  verdict.command = command;
  verdict.ok = true;
  return verdict;
}

std::shared_ptr<const Buffer> MakeBuffer(const std::string& text,
                                         std::optional<std::size_t> printed = std::nullopt,
                                         bool from_end = false) {
  return std::make_shared<const Buffer>("o1", "", VerdictOf("seq 1 10"), text,
                                        ExtentOf(text, printed, from_end));
}

std::string Numbered(std::size_t count) {
  std::string text;
  for (std::size_t i = 1; i <= count; ++i) text += std::to_string(i) + "\n";
  return text;
}

}  // namespace

TEST_CASE("A buffer's lines end where its newlines do", "[paging]") {
  auto buffer = MakeBuffer("alpha\nbeta\n");
  REQUIRE(buffer->lines() == 2);
  REQUIRE(buffer->line(0) == "alpha");
  REQUIRE(buffer->line(1) == "beta");

  auto unterminated = MakeBuffer("alpha\nbeta");
  REQUIRE(unterminated->lines() == 2);
  REQUIRE(unterminated->line(1) == "beta");

  REQUIRE(MakeBuffer("")->lines() == 0);
}

TEST_CASE("A blank line is still a line", "[paging]") {
  auto buffer = MakeBuffer("a\n\nb\n");
  REQUIRE(buffer->lines() == 3);
  REQUIRE(buffer->line(1).empty());
  REQUIRE(buffer->line(2) == "b");
}

TEST_CASE("A first look starts at the head or at the end", "[paging]") {
  auto buffer = MakeBuffer(Numbered(10));

  const auto head = Read(*buffer, Anchor::Head(), 3);
  REQUIRE(head.text == "1\n2\n3\n");
  REQUIRE(head.first == 1);
  REQUIRE(head.last == 3);

  const auto tail = Read(*buffer, Anchor::Tail(), 3);
  REQUIRE(tail.text == "8\n9\n10\n");
  REQUIRE(tail.first == 8);
  REQUIRE(tail.last == 10);

  // Fewer lines than a page is the whole output, from either end.
  REQUIRE(Read(*buffer, Anchor::Head(), 20).first == 1);
  REQUIRE(Read(*buffer, Anchor::Tail(), 20).first == 1);
}

TEST_CASE("A page names the pages either side of it", "[paging]") {
  auto buffer = MakeBuffer(Numbered(10));

  const auto head = Read(*buffer, Anchor::Head(), 3);
  REQUIRE_FALSE(head.earlier.has_value());
  REQUIRE(head.later.has_value());
  REQUIRE(head.later->ToString() == "o1:3");

  const auto middle = Read(*buffer, Anchor::At(Cursor{"o1", 3}), 3);
  REQUIRE(middle.text == "4\n5\n6\n");
  REQUIRE(middle.earlier->line == 0);
  REQUIRE(middle.later->line == 6);

  const auto tail = Read(*buffer, Anchor::Tail(), 3);
  REQUIRE(tail.earlier->line == 4);
  REQUIRE_FALSE(tail.later.has_value());
}

TEST_CASE("A page past the end holds no line", "[paging]") {
  auto buffer = MakeBuffer(Numbered(3));
  const auto page = Read(*buffer, Anchor::At(Cursor{"o1", 3}), 5);
  REQUIRE(page.first == 0);
  REQUIRE(page.last == 0);
  REQUIRE(page.text.empty());
}

TEST_CASE("A page of a truncated head counts from the first line", "[paging]") {
  auto buffer = MakeBuffer(Numbered(2), 500);
  const auto page = Read(*buffer, Anchor::Head(), 10);

  REQUIRE(buffer->extent().truncated());
  REQUIRE(buffer->extent().skipped() == 0);
  REQUIRE(page.first == 1);
  REQUIRE(page.last == 2);
  REQUIRE_FALSE(page.later.has_value());
}

TEST_CASE("A page of a truncated end counts against the whole output", "[paging]") {
  // The last two lines of five hundred, which is what an end-kept capture leaves.
  auto buffer = MakeBuffer("499\n500\n", 500, true);
  const auto page = Read(*buffer, Anchor::Tail(), 10);

  REQUIRE(buffer->extent().skipped() == 498);
  REQUIRE(page.first == 499);
  REQUIRE(page.last == 500);
}

TEST_CASE("A cursor names the buffer and the line", "[paging]") {
  REQUIRE(Cursor{"o3", 120}.ToString() == "o3:120");

  const auto parsed = Cursor::Parse("o3:120");
  REQUIRE(parsed.has_value());
  REQUIRE(parsed->buffer == "o3");
  REQUIRE(parsed->line == 120);
}

TEST_CASE("A string that is not a cursor is refused", "[paging]") {
  REQUIRE_FALSE(Cursor::Parse("").has_value());
  REQUIRE_FALSE(Cursor::Parse("o1").has_value());
  REQUIRE_FALSE(Cursor::Parse(":3").has_value());
  REQUIRE_FALSE(Cursor::Parse("o1:").has_value());
  REQUIRE_FALSE(Cursor::Parse("o1:1a").has_value());
  REQUIRE_FALSE(Cursor::Parse("o1:-1").has_value());
  REQUIRE_FALSE(Cursor::Parse("o1:9999999999999999").has_value());
}

TEST_CASE("An anchor is one value with three forms", "[paging]") {
  REQUIRE(Anchor::Parse("head")->is_cursor() == false);
  REQUIRE(Anchor::Parse("head")->from_end() == false);
  REQUIRE(Anchor::Parse("tail")->from_end() == true);

  const auto at = Anchor::Parse("o3:120");
  REQUIRE(at.has_value());
  REQUIRE(at->is_cursor());
  REQUIRE(at->cursor().line == 120);

  REQUIRE_FALSE(Anchor::Parse("middle").has_value());
  REQUIRE_FALSE(Anchor::Parse("").has_value());
}

TEST_CASE("A buffer is found by the id its cursor names", "[paging]") {
  Pager pager;
  const auto stored = pager.Store(core::Captured{"a\nb\n", ExtentOf("a\nb\n")}, VerdictOf("ls"));
  REQUIRE(stored->id().front() == 'o');

  const auto found = pager.Find(stored->id());
  REQUIRE(found != nullptr);
  REQUIRE(found->lines() == 2);
  REQUIRE(pager.Find("o404") == nullptr);
}

TEST_CASE("An id written by another pager names nothing here", "[paging]") {
  // The id carries the mark of the pager that wrote it, so a cursor out of a resumed
  // transcript, or out of another process's answer — is refused instead of reading a namesake.
  // A bare `o1` would make the first run of every process the same run.
  Pager yesterday;
  Pager today;

  const auto before = yesterday.Store(core::Captured{"yesterday\n", {}}, VerdictOf("ls"));
  const auto after = today.Store(core::Captured{"today\n", {}}, VerdictOf("ls"));

  REQUIRE(before->id() != after->id());
  REQUIRE(today.Find(before->id()) == nullptr);
  REQUIRE(today.Find(after->id()) != nullptr);
}

TEST_CASE("The pager drops the oldest buffer when the budget is spent", "[paging]") {
  Budget budget;
  budget.retain_bytes = 16;
  Pager pager(budget);

  auto first = pager.Store(core::Captured{std::string(10, 'a'), {}}, VerdictOf("ls"));
  auto second = pager.Store(core::Captured{std::string(10, 'b'), {}}, VerdictOf("ls"));

  REQUIRE(pager.Find(first->id()) == nullptr);
  REQUIRE(pager.Find(second->id()) != nullptr);
  // The buffer just stored survives even when it alone exceeds the budget.
  REQUIRE(second->lines() == 1);
}

TEST_CASE("The pager keeps the number of buffers its budget names", "[paging]") {
  Pager pager;
  std::vector<std::string> ids;
  for (std::size_t i = 0; i < pager.budget().retain_buffers + 2; ++i) {
    ids.push_back(pager.Store(core::Captured{"x" + std::to_string(i) + "\n", {}},
                              VerdictOf("ls"))
                      ->id());
  }

  REQUIRE(pager.Find(ids.front()) == nullptr);
  REQUIRE(pager.Find(ids.back()) != nullptr);
}

TEST_CASE("Two runs of one command share a source and not a buffer", "[paging]") {
  Pager pager;
  auto first = pager.Store(core::Captured{"build 1\n", {}}, VerdictOf("ninja -j8"),
                           "ninja -j8\x1f/repo");
  auto second = pager.Store(core::Captured{"build 2\n", {}}, VerdictOf("ninja -j8"),
                            "ninja -j8\x1f/repo");
  auto elsewhere = pager.Store(core::Captured{"other\n", {}}, VerdictOf("ninja -j8"),
                               "ninja -j8\x1f/tmp");

  REQUIRE(first->source() == second->source());
  REQUIRE(first->id() != second->id());
  REQUIRE(elsewhere->source() != first->source());
}

TEST_CASE("An answer is recorded with a rank and a source, and no cursor", "[paging]") {
  // A delegated answer is not a page: there is no window to read and no buffer to find. What
  // it has is the pair the projection compares -- a source and a rank -- because that is what
  // makes two answers to one question two runs of one source rather than two unrelated texts.
  Pager pager;
  const auto verdict = VerdictOf("ask_dir .");
  const auto first = pager.Record("first answer\n", verdict, "dir\x1fwhat is it");
  const auto second = pager.Record("second answer\n", verdict, "dir\x1fwhat is it");

  // One question, two runs: the source is the question and the id is the run.
  REQUIRE(first->source() == second->source());
  REQUIRE(first->id() != second->id());
  REQUIRE(first->source() == SourceIdFor("dir\x1fwhat is it"));

  // The order is the pager's, so it continues a transcript's rather than starting over.
  REQUIRE(second->rank() > first->rank());

  // Nothing offers a cursor into an answer, so a write-only record is not a hidden page.
  REQUIRE(pager.Find(first->id()) == nullptr);
  // An answer is wholly kept: no second window means nothing reads it as truncated.
  REQUIRE_FALSE(first->extent().truncated());
}

TEST_CASE("Two answers to different questions share no source", "[paging]") {
  Pager pager;
  const auto verdict = VerdictOf("ask_dir .");
  // The directory is part of the question, as it is for a command: the same words asked of two
  // places ask two different things, and only an answer can tell them apart.
  const auto here = pager.Record("a\n", verdict, ".\x1f" "review");
  const auto there = pager.Record("b\n", verdict, "other\x1f" "review");
  const auto other_question = pager.Record("c\n", verdict, ".\x1f" "fix");

  REQUIRE(here->source() != there->source());
  REQUIRE(here->source() != other_question->source());
}

TEST_CASE("A run stored without a source has no source id", "[paging]") {
  Pager pager;
  REQUIRE(pager.Store(core::Captured{"a\n", {}}, VerdictOf("ls"))->source().empty());
}

TEST_CASE("The id of a question survives the process that asked it", "[paging]") {
  // Derived from the question rather than counted. A counter starts over with the process,
  // and a resumed transcript would read the new s1 as the old s1 — two questions wearing
  // one name, which is the one thing supersession cannot survive.
  Pager before;
  Pager after;
  const auto first = before.Store(core::Captured{"a\n", {}}, VerdictOf("ls"), "ls\x1f/repo");
  const auto again = after.Store(core::Captured{"a\n", {}}, VerdictOf("ls"), "ls\x1f/repo");

  REQUIRE(first->source() == again->source());
  REQUIRE(first->source() != first->id());
}

TEST_CASE("A receipt the pager writes is one it can read back", "[paging]") {
  // The envelope has one definition, so the writer in the tool and the reader in the
  // projection cannot disagree about where a page came from.
  Pager pager;
  auto buffer = pager.Store(core::Captured{"one\ntwo\nthree\n", {}}, VerdictOf("seq 1 3"),
                            "seq 1 3\x1f/repo");
  const Page page = Read(*buffer, Anchor::Head(), 2);

  const std::string receipt = boost::json::serialize(Envelope(*buffer, page));
  const auto origin = OriginOf(receipt);

  REQUIRE(origin.has_value());
  REQUIRE(origin->source == buffer->source());
  REQUIRE(origin->buffer == buffer->id());
  REQUIRE(origin->rank == buffer->rank());

  // Anything that is not a page receipt names no run, so nothing supersedes it.
  REQUIRE_FALSE(OriginOf("just text").has_value());
  REQUIRE_FALSE(OriginOf(R"({"success":true})").has_value());

  // A session node stores the same three fields on their own, and the pair that writes and
  // reads them is the pair this receipt is read by.
  const auto stored = OriginFromJson(OriginToJson(*origin));
  REQUIRE(stored.has_value());
  REQUIRE(stored->source == origin->source);
  REQUIRE(stored->buffer == origin->buffer);
  REQUIRE(stored->rank == origin->rank);
}

TEST_CASE("A receipt without a rank names no order", "[paging]") {
  // Receipts written before the rank was its own field carry only the id, and the id no
  // longer spells an order. Such a page is kept rather than superseded: one page too many
  // costs tokens, while calling the wrong page the older one loses it.
  const auto origin = OriginOf(R"({"buffer":{"id":"o1","source":"s1"},"page":{"first":1}})");
  REQUIRE(origin.has_value());
  REQUIRE(origin->rank == 0);

  const auto ranked = OriginOf(R"({"buffer":{"id":"o9","source":"s1","rank":4}})");
  REQUIRE(ranked.has_value());
  REQUIRE(ranked->rank == 4);
}

TEST_CASE("A pager opening a transcript continues its ranking", "[paging]") {
  // Ranks compare against each other, so the first run after a restart has to arrive after
  // the pages the transcript already holds; starting over would freeze supersession for good.
  Pager pager;
  pager.ContinueRankingFrom(7);
  REQUIRE(pager.Store(core::Captured{"a\n", {}}, VerdictOf("ls"))->rank() == 8);

  // A transcript with no pages in it leaves the ranking where it was.
  Pager fresh;
  fresh.ContinueRankingFrom(0);
  REQUIRE(fresh.Store(core::Captured{"a\n", {}}, VerdictOf("ls"))->rank() == 1);
}

namespace {

// A payload is stored the way an attachment is: bytes, a media type and a name, with no line
// index behind it.
std::shared_ptr<const Buffer> AttachBytes(Pager& pager, const std::string& bytes,
                                          const std::string& media_type = "image/png") {
  return pager.Attach(bytes, media_type, "shot.png");
}

}  // namespace

TEST_CASE("An attached payload is found by its id and reads back byte for byte", "[paging]") {
  Pager pager;
  const std::string bytes("\x89PNG\r\n\x1a\n\x00\x01\x02", 12);
  const auto stored = AttachBytes(pager, bytes);
  REQUIRE(stored != nullptr);

  // The bytes survive exactly: an attachment is not text and nothing here treats it as one.
  const auto found = pager.FindPayload(stored->id());
  REQUIRE(found != nullptr);
  REQUIRE(found->payload() == bytes);
  REQUIRE(found->IsPayload());
  REQUIRE(found->media_type() == "image/png");
  REQUIRE(found->name() == "shot.png");
  // No lines, so nothing that pages can mistake it for output worth reading.
  REQUIRE(found->lines() == 0);
}

TEST_CASE("An attached payload takes no rank and is not the newest run", "[paging]") {
  // A bare line number means the newest run of a command. A picture is not one, and a payload
  // that answered here would make `at: "12"` read from a screenshot.
  Pager pager;
  const auto stored = AttachBytes(pager, "picture");
  REQUIRE(stored->rank() == 0);
  REQUIRE(pager.Newest() == nullptr);
  REQUIRE(pager.Find(stored->id()) == nullptr);
}

TEST_CASE("A payload over the bound is refused rather than stored", "[paging]") {
  // The picture's own bound, since that is the medium the helper attaches: setting the general
  // one would leave the picture governed by a default and the test proving nothing.
  Budget budget;
  budget.max_image_bytes = 8;
  Pager pager(budget);

  REQUIRE(AttachBytes(pager, "12345678") != nullptr);
  // One byte over: refused with nothing, which is what lets a caller name the file it could not
  // take instead of failing a turn later at the provider.
  REQUIRE(AttachBytes(pager, "123456789") == nullptr);
}

TEST_CASE("Old payloads are evicted against the payload bound, not the command one", "[paging]") {
  // The two pools are separate on purpose: a screenshot must not evict the log a model is still
  // reading, and a page read must not evict the picture the turn is about.
  Budget budget;
  budget.retain_payload_bytes = 20;  // room for two of the three below
  budget.max_image_bytes = 16;
  Pager pager(budget);

  const auto first = AttachBytes(pager, "aaaaaaaa");
  const auto second = AttachBytes(pager, "bbbbbbbb");
  const auto third = AttachBytes(pager, "cccccccc");
  REQUIRE(first != nullptr);
  REQUIRE(second != nullptr);
  REQUIRE(third != nullptr);
  // Oldest first, and only down to the bound: the two newest payloads survive and the one a
  // reader stopped looking at longest ago is the one that went.
  REQUIRE(pager.FindPayload(first->id()) == nullptr);
  REQUIRE(pager.FindPayload(second->id()) != nullptr);
  REQUIRE(pager.FindPayload(third->id()) != nullptr);
}

TEST_CASE("Each medium is held to its own bound", "[paging]") {
  // The reason the bounds are split: a recording and a screenshot differ by an order of
  // magnitude, and a single number serving both would have to be chosen for the larger. Here
  // the picture bound is the small one, so a recording of the same size is taken while a
  // picture is not -- the difference is the medium, not the length.
  Budget budget;
  budget.max_image_bytes = 8;
  budget.max_audio_bytes = 64;
  budget.max_payload_bytes = 16;
  Pager pager(budget);

  REQUIRE(pager.PayloadBound("image/png") == 8);
  REQUIRE(pager.PayloadBound("audio/wav") == 64);
  REQUIRE(pager.PayloadBound("audio/mpeg") == 64);
  // The subtype does not matter: the top-level type is what names the medium.
  REQUIRE(pager.PayloadBound("text/plain") == 16);
  REQUIRE(pager.PayloadBound("application/pdf") == 16);

  REQUIRE(AttachBytes(pager, std::string(32, 'a'), "image/png") == nullptr);
  REQUIRE(AttachBytes(pager, std::string(32, 'a'), "audio/wav") != nullptr);
}

TEST_CASE("A medium with no bound of its own falls back to the general one", "[paging]") {
  // A file type this build has never heard of is still storable: the bound that names no
  // medium exists so that a new type is taken under the general rule rather than refused for
  // having no rule at all.
  Budget budget;
  budget.max_image_bytes = 100;
  budget.max_audio_bytes = 100;
  budget.max_payload_bytes = 4;
  Pager pager(budget);

  REQUIRE(pager.PayloadBound("application/octet-stream") == 4);
  REQUIRE(AttachBytes(pager, "12345", "application/octet-stream") == nullptr);
  REQUIRE(AttachBytes(pager, "1234", "application/octet-stream") != nullptr);
}
