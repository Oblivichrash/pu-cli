// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/origin.hpp"

#include "pu/core/json.hpp"

namespace pu::session {

namespace {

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
  if (receipt.empty() || receipt.front() != '{') return std::string(receipt);

  boost::json::value parsed;
  try {
    parsed = boost::json::parse(receipt);
  } catch (const std::exception&) {
    return std::string(receipt);
  }
  if (!parsed.is_object()) return std::string(receipt);
  const boost::json::object& held = parsed.as_object();

  boost::json::object tombstone;
  const auto lift = [&held, &tombstone](std::string_view key) {
    const auto found = held.find(key);
    if (found != held.end()) tombstone[key] = found->value();
  };
  lift("success");
  lift("blocked");
  lift("error");
  lift("exit_code");
  lift("refusal");
  if (const auto buffer = held.find("buffer"); buffer != held.end() && buffer->value().is_object()) {
    tombstone["buffer"] = json::Keep(buffer->value().as_object(), {"id", "source"});
  }
  for (const std::string_view key : {"stored", "extent"}) {
    const auto found = held.find(key);
    if (found != held.end() && found->value().is_object()) tombstone[key] = found->value();
  }
  if (const auto verdict = held.find("verdict"); verdict != held.end() && verdict->value().is_object()) {
    boost::json::object kept =
        json::Keep(verdict->value().as_object(), {"command", "cwd", "exit_code", "ok", "error", "stopped"});
    if (!kept.empty()) tombstone["verdict"] = std::move(kept);
  }
  lift("command");
  lift("cwd");

  const bool conclusion = tombstone.contains("buffer") && !tombstone.contains("lines") &&
                          !tombstone.contains("stored") && !tombstone.contains("extent");
  if (conclusion) return std::string(receipt);

  tombstone["elided"] = "tombstone";
  return boost::json::serialize(tombstone);
}

}  // namespace pu::session
