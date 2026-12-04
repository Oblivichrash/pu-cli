// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace pu::text {

// A transport error's `what()` ends with where it was raised — "[system:111 at ... (line):5
// in function '...']" — which is the implementation's business, not the reader's. What is
// left is the reason: "connect: Connection refused". Kept verbatim when there is nothing
// to cut, so a message this function does not understand is not silently emptied.
inline std::string ReadableError(std::string_view what) {
  const std::size_t opened = what.find('[');
  if (opened == std::string_view::npos) return std::string(what);
  const std::size_t closed = what.find(']', opened);
  if (closed == std::string_view::npos) return std::string(what);

  std::string kept(what.substr(0, opened));
  while (!kept.empty() && (kept.back() == ' ' || kept.back() == ':')) kept.pop_back();

  std::string rest(what.substr(closed + 1));
  const std::size_t begin = rest.find_first_not_of(' ');
  if (begin != std::string::npos) {
    rest.erase(0, begin);
    if (!kept.empty()) kept += ' ';
    kept += rest;
  }
  return kept;
}


inline constexpr std::string_view kUtf8ReplacementCharacter = "\xEF\xBF\xBD";  // U+FFFD

// The names a reader is offered, in the order the table gives them, with one separator
// between and none at either end. Every "here is the list of legal values" message in this
// codebase is this function; written out by hand it is four lines that drift.
//
// `Render` turns an element into what the reader should see, which is where a quoted list
// (`'a', 'b'`) and a bare one (`a, b`) differ. A single renderer rather than two functions
// because the separator and the empty-list rule are the same in both.
template <typename Range, typename Render>
std::string Join(const Range& items, std::string_view separator, Render render) {
  std::string out;
  for (const auto& item : items) {
    if (!out.empty()) out += separator;
    out += render(item);
  }
  return out;
}

template <typename Range>
std::string Join(const Range& items, std::string_view separator = ", ") {
  return Join(items, separator,
              [](const auto& item) { return std::string(std::string_view(item)); });
}

// A list of words quoted one by one: what a message names when the value is typed verbatim,
// as a pattern or a tool name is.
template <typename Range>
std::string JoinQuoted(const Range& items, std::string_view separator = ", ") {
  return Join(items, separator, [](const auto& item) {
    std::string quoted("'");
    quoted += item;
    quoted += "'";
    return quoted;
  });
}

namespace detail {

inline constexpr unsigned int kMaxCodePoint = 0x10FFFF;
inline constexpr unsigned int kSurrogateFirst = 0xD800;
inline constexpr unsigned int kSurrogateLast = 0xDFFF;

constexpr bool IsContinuationByte(unsigned char byte) { return (byte & 0xC0) == 0x80; }

constexpr std::size_t SequenceLength(unsigned char lead) {
  struct LeadPattern {
    unsigned char mask;
    unsigned char value;
    std::size_t length;
  };
  constexpr LeadPattern kPatterns[] = {
      {0x80, 0x00, 1},
      {0xE0, 0xC0, 2},
      {0xF0, 0xE0, 3},
      {0xF8, 0xF0, 4},
  };
  for (const LeadPattern& pattern : kPatterns) {
    if ((lead & pattern.mask) == pattern.value) return pattern.length;
  }
  return 0;
}

constexpr unsigned int DecodeCodePoint(std::string_view text, std::size_t index,
                                       std::size_t length) {
  constexpr unsigned char kLeadPayloadMask[] = {0x7F, 0x1F, 0x0F, 0x07};
  constexpr unsigned char kContinuationPayloadMask = 0x3F;

  unsigned int code_point = static_cast<unsigned char>(text[index]) & kLeadPayloadMask[length - 1];
  for (std::size_t offset = 1; offset < length; ++offset) {
    code_point = (code_point << 6) |
                 (static_cast<unsigned char>(text[index + offset]) & kContinuationPayloadMask);
  }
  return code_point;
}

constexpr bool IsOverlong(std::size_t length, unsigned int code_point) {
  return (length == 2 && code_point < 0x80) || (length == 3 && code_point < 0x800) ||
         (length == 4 && code_point < 0x10000);
}

constexpr bool IsSurrogate(unsigned int code_point) {
  return code_point >= kSurrogateFirst && code_point <= kSurrogateLast;
}

inline std::optional<std::size_t> ValidSequenceLength(std::string_view text, std::size_t index) {
  const std::size_t length = SequenceLength(static_cast<unsigned char>(text[index]));
  if (length == 0 || index + length > text.size()) return std::nullopt;

  for (std::size_t offset = 1; offset < length; ++offset) {
    if (!IsContinuationByte(static_cast<unsigned char>(text[index + offset]))) {
      return std::nullopt;
    }
  }

  const unsigned int code_point = DecodeCodePoint(text, index, length);
  if (IsOverlong(length, code_point) || IsSurrogate(code_point) || code_point > kMaxCodePoint) {
    return std::nullopt;
  }
  return length;
}

}  // namespace detail

inline bool IsValidUtf8(std::string_view text) {
  for (std::size_t index = 0; index < text.size();) {
    const std::optional<std::size_t> length = detail::ValidSequenceLength(text, index);
    if (!length) return false;
    index += *length;
  }
  return true;
}

inline std::string SanitizeUtf8(std::string_view text) {
  std::string result;
  result.reserve(text.size());
  for (std::size_t index = 0; index < text.size();) {
    const std::optional<std::size_t> length = detail::ValidSequenceLength(text, index);
    if (!length) {
      result += kUtf8ReplacementCharacter;
      ++index;
      continue;
    }
    result.append(text.data() + index, *length);
    index += *length;
  }
  return result;
}

// The standard alphabet with padding, which is what every provider's `data:` URL expects: a
// picture is bytes, and a JSON string cannot carry a byte that is not valid UTF-8.
//
// Written here rather than pulled in because it is twenty lines and the alternative is a
// dependency in a layer that formats text for everyone above it.
inline std::string EncodeBase64(std::string_view bytes) {
  constexpr std::string_view kAlphabet =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  // Four characters per three bytes, rounded up; the padding fills the last group.
  out.reserve(((bytes.size() + 2) / 3) * 4);

  std::size_t index = 0;
  while (index + 3 <= bytes.size()) {
    const std::uint32_t group = (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[index])) << 16) |
                                (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[index + 1])) << 8) |
                                static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[index + 2]));
    out.push_back(kAlphabet[(group >> 18) & 0x3f]);
    out.push_back(kAlphabet[(group >> 12) & 0x3f]);
    out.push_back(kAlphabet[(group >> 6) & 0x3f]);
    out.push_back(kAlphabet[group & 0x3f]);
    index += 3;
  }

  const std::size_t remaining = bytes.size() - index;
  if (remaining == 1) {
    const std::uint32_t group =
        static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[index])) << 16;
    out.push_back(kAlphabet[(group >> 18) & 0x3f]);
    out.push_back(kAlphabet[(group >> 12) & 0x3f]);
    out.append("==");
  } else if (remaining == 2) {
    const std::uint32_t group =
        (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[index])) << 16) |
        (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[index + 1])) << 8);
    out.push_back(kAlphabet[(group >> 18) & 0x3f]);
    out.push_back(kAlphabet[(group >> 12) & 0x3f]);
    out.push_back(kAlphabet[(group >> 6) & 0x3f]);
    out.push_back('=');
  }
  return out;
}

inline std::string_view Trim(std::string_view text) {
  constexpr std::string_view kWhitespace = " \t\r\n";
  const std::size_t first = text.find_first_not_of(kWhitespace);
  if (first == std::string_view::npos) return {};
  const std::size_t last = text.find_last_not_of(kWhitespace);
  return text.substr(first, last - first + 1);
}

inline std::string CollapseWhitespace(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  bool pending_space = false;
  for (const char c : text) {
    if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
      pending_space = !out.empty();
      continue;
    }
    if (pending_space) out += ' ';
    pending_space = false;
    out += c;
  }
  return out;
}

inline bool EndsWithPartialSequence(std::string_view text) {
  if (text.empty()) return false;

  std::size_t index = text.size();
  while (index > 0 && detail::IsContinuationByte(static_cast<unsigned char>(text[index - 1]))) {
    --index;
  }
  if (index == 0) return true;

  const std::size_t length = detail::SequenceLength(static_cast<unsigned char>(text[index - 1]));
  if (length <= 1) return false;  // ASCII, or a lead byte that begins no sequence at all
  return text.size() - (index - 1) < length;
}

}  // namespace pu::text
