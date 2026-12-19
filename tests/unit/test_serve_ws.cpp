// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "tests/mocks/serve_harness.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
namespace websocket = beast::websocket;
using tcp = net::ip::tcp;
using namespace std::chrono_literals;

namespace {

std::string FrameType(const boost::json::value& frame) {
  return boost::json::value_to<std::string>(frame.at("type"));
}

class Page {
 public:
  explicit Page(int port, const std::string& client = {}) : ws_(ioc_) {
    tcp::resolver resolver(ioc_);
    const auto endpoints = resolver.resolve(pu::tests::kServeHost, std::to_string(port));
    beast::get_lowest_layer(ws_).connect(endpoints);
    const std::string target = client.empty() ? "/ws" : "/ws?client=" + client;
    ws_.handshake(std::string(pu::tests::kServeHost) + ":" + std::to_string(port), target);
  }

  Page(const Page&) = delete;
  Page& operator=(const Page&) = delete;

  void Run(const std::string& text) {
    Send(boost::json::value{{"type", "run"}, {"payload", {{"text", text}}}});
  }

  void Cancel() { Send(boost::json::value{{"type", "cancel"}}); }

  std::optional<boost::json::value> Read(int timeout_ms) {
    beast::get_lowest_layer(ws_).expires_after(std::chrono::milliseconds(timeout_ms));
    beast::flat_buffer buffer;
    beast::error_code ec;
    ws_.read(buffer, ec);

    if (ec) return std::nullopt;
    try {
      return boost::json::parse(beast::buffers_to_string(buffer.data()));
    } catch (const std::exception&) {
      return std::nullopt;
    }
  }

  std::vector<boost::json::value> ReadUntilEnd(int timeout_ms) {
    std::vector<boost::json::value> frames;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
      const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                            deadline - std::chrono::steady_clock::now())
                            .count();
      const auto frame = Read(static_cast<int>(left));
      if (!frame) return {};
      frames.push_back(*frame);
      const std::string type = FrameType(*frame);
      if (type == "done" || type == "error") return frames;
    }
    return {};
  }

  void Abort() {
    beast::error_code ec;
    beast::get_lowest_layer(ws_).socket().close(ec);
  }

 private:
  void Send(const boost::json::value& frame) {
    ws_.write(net::buffer(boost::json::serialize(frame)));
  }

  net::io_context ioc_;
  websocket::stream<beast::tcp_stream> ws_;
};


std::string BodyText(const std::vector<boost::json::value>& frames) {
  std::map<std::string, bool> is_text;
  for (const auto& frame : frames) {
    if (FrameType(frame) != "block_start") continue;
    const boost::json::object& payload = frame.at("payload").as_object();
    const std::string id = boost::json::value_to<std::string>(payload.at("id"));
    is_text[id] = boost::json::value_to<std::string>(payload.at("kind")) == "text";
  }
  std::map<std::string, std::string> text_by_id;
  for (const auto& frame : frames) {
    if (FrameType(frame) != "block_delta") continue;
    const boost::json::object& payload = frame.at("payload").as_object();
    const std::string id = boost::json::value_to<std::string>(payload.at("id"));
    if (!is_text[id]) continue;
    text_by_id[id] += boost::json::value_to<std::string>(payload.at("text"));
  }
  std::string text;
  for (const auto& [id, part] : text_by_id) text += part;
  return text;
}

boost::json::value StoredConversation(pu::tests::ServeHarness& harness) {
  return boost::json::parse(harness.Client().Get("/api/history")).at("messages");
}

void WaitForTheTurnToReachTheEndpoint(pu::tests::ServeHarness& harness) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (std::chrono::steady_clock::now() < deadline) {
    if (harness.ChatRequests() > 0) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  FAIL("the turn never reached the endpoint");
}

void RequireOnlyTheQuestion(const boost::json::value& history, const std::string& question) {
  REQUIRE(history.is_array());
  REQUIRE(history.as_array().size() == 1);
  REQUIRE(boost::json::value_to<std::string>(history.as_array()[0].at("role")) == "user");
  REQUIRE(boost::json::value_to<std::string>(history.as_array()[0].at("content")) == question);
}

// A messages endpoint whose only reply is two consecutive thinking blocks followed
// by answer text. It lets a WebSocket test check that the page sees exactly the
// boundaries the provider emitted.
class TwoReasoningBlocksEndpoint : public pu::tests::FakeHttpServer {
 public:
  TwoReasoningBlocksEndpoint()
      : FakeHttpServer([](const http::request<http::string_body>& req) {
          http::response<http::string_body> res;
          if (req.target() == "/messages" && req.method() == http::verb::post) {
            res.result(http::status::ok);
            res.set(http::field::content_type, "text/event-stream");
            res.body() =
                "event: message_start\n"
                "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-sonnet-4-20250514\","
                "\"usage\":{\"input_tokens\":1}}}\n\n"
                "event: content_block_start\n"
                "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
                "event: content_block_delta\n"
                "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"first\"}}\n\n"
                "event: content_block_stop\n"
                "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
                "event: content_block_start\n"
                "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
                "event: content_block_delta\n"
                "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"second\"}}\n\n"
                "event: content_block_stop\n"
                "data: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
                "event: content_block_start\n"
                "data: {\"type\":\"content_block_start\",\"index\":2,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                "event: content_block_delta\n"
                "data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"text_delta\",\"text\":\"OK\"}}\n\n"
                "event: content_block_stop\n"
                "data: {\"type\":\"content_block_stop\",\"index\":2}\n\n"
                "event: message_stop\n"
                "data: {\"type\":\"message_stop\"}\n\n";
          } else {
            res.result(http::status::not_found);
          }
          res.prepare_payload();
          return res;
        }) {}
};

// A messages endpoint that thinks and then calls write_file in its first reply,
// then answers with plain text. It lets a WebSocket test check that a tool drawn
// from tool_end alone is still a top-level peer of the reasoning block.
class ThinkingThenToolEndpoint : public pu::tests::FakeHttpServer {
 public:
  ThinkingThenToolEndpoint()
      : FakeHttpServer([calls = std::make_shared<std::atomic<int>>(0)](
                           const http::request<http::string_body>& req) {
          http::response<http::string_body> res;
          if (req.target() == "/messages" && req.method() == http::verb::post) {
            res.result(http::status::ok);
            res.set(http::field::content_type, "text/event-stream");
            if (calls->fetch_add(1) == 0) {
              res.body() =
                  "event: message_start\n"
                  "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-sonnet-4-20250514\","
                  "\"usage\":{\"input_tokens\":1}}}\n\n"
                  "event: content_block_start\n"
                  "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
                  "event: content_block_delta\n"
                  "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"writing\"}}\n\n"
                  "event: content_block_stop\n"
                  "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
                  "event: content_block_start\n"
                  "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"tool_use\",\"id\":\"toolu_01\",\"name\":\"write_file\",\"input\":{}}}\n\n"
                  "event: content_block_delta\n"
                  "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"path\\\":\\\"note.txt\\\",\\\"content\\\":\\\"hi\\\"}\"}}\n\n"
                  "event: content_block_stop\n"
                  "data: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
                  "event: message_delta\n"
                  "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"},\"usage\":{\"output_tokens\":57}}\n\n"
                  "event: message_stop\n"
                  "data: {\"type\":\"message_stop\"}\n\n";
            } else {
              res.body() =
                  "event: message_start\n"
                  "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-sonnet-4-20250514\","
                  "\"usage\":{\"input_tokens\":1}}}\n\n"
                  "event: content_block_start\n"
                  "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                  "event: content_block_delta\n"
                  "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"OK\"}}\n\n"
                  "event: content_block_stop\n"
                  "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
                  "event: message_stop\n"
                  "data: {\"type\":\"message_stop\"}\n\n";
            }
          } else {
            res.result(http::status::not_found);
          }
          res.prepare_payload();
          return res;
        }) {}
};

// A messages endpoint whose first reply writes text and then calls write_file,
// and whose second reply writes more text. It reproduces the live-order bug:
// both text spans used to be streamed under one block id, so the second span
// appeared at the first block's position until the page was refreshed.
class TextThenToolEndpoint : public pu::tests::FakeHttpServer {
 public:
  TextThenToolEndpoint()
      : FakeHttpServer([calls = std::make_shared<std::atomic<int>>(0)](
                           const http::request<http::string_body>& req) {
          http::response<http::string_body> res;
          if (req.target() != "/messages" || req.method() != http::verb::post) {
            res.result(http::status::not_found);
            res.prepare_payload();
            return res;
          }
          res.result(http::status::ok);
          res.set(http::field::content_type, "text/event-stream");
          if (calls->fetch_add(1) == 0) {
            res.body() =
                "event: message_start\n"
                "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-sonnet-4-20250514\","
                "\"usage\":{\"input_tokens\":1}}}\n\n"
                "event: content_block_start\n"
                "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                "event: content_block_delta\n"
                "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"before\"}}\n\n"
                "event: content_block_stop\n"
                "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
                "event: content_block_start\n"
                "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"tool_use\",\"id\":\"toolu_02\",\"name\":\"write_file\",\"input\":{}}}\n\n"
                "event: content_block_delta\n"
                "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"path\\\":\\\"note.txt\\\",\\\"content\\\":\\\"hi\\\"}\"}}\n\n"
                "event: content_block_stop\n"
                "data: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
                "event: message_delta\n"
                "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"},\"usage\":{\"output_tokens\":57}}\n\n"
                "event: message_stop\n"
                "data: {\"type\":\"message_stop\"}\n\n";
          } else {
            res.body() =
                "event: message_start\n"
                "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-sonnet-4-20250514\","
                "\"usage\":{\"input_tokens\":1}}}\n\n"
                "event: content_block_start\n"
                "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                "event: content_block_delta\n"
                "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"after\"}}\n\n"
                "event: content_block_stop\n"
                "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
                "event: message_stop\n"
                "data: {\"type\":\"message_stop\"}\n\n";
          }
          res.prepare_payload();
          return res;
        }) {}
};

std::vector<boost::json::value> ReasoningStarts(const std::vector<boost::json::value>& frames) {
  std::vector<boost::json::value> starts;
  for (const auto& frame : frames) {
    if (FrameType(frame) != "block_start") continue;
    if (boost::json::value_to<std::string>(frame.at("payload").at("kind")) == "reasoning") starts.push_back(frame);
  }
  return starts;
}

std::vector<boost::json::value> ToolFrames(const std::vector<boost::json::value>& frames,
                                           const std::string& type) {
  std::vector<boost::json::value> result;
  for (const auto& frame : frames) {
    if (FrameType(frame) == type) result.push_back(frame);
  }
  return result;
}

std::string ReasoningText(const std::vector<boost::json::value>& frames,
                          const std::string& block_id) {
  std::string text;
  for (const auto& frame : frames) {
    if (FrameType(frame) != "block_delta") continue;
    const auto& payload = frame.at("payload").as_object();
    if (boost::json::value_to<std::string>(payload.at("id")) != block_id) continue;
    text += boost::json::value_to<std::string>(payload.at("text"));
  }
  return text;
}

}  // namespace

TEST_CASE("A turn that throws ends the turn and not the server", "[serve][ws]") {
  pu::tests::ServeHarness harness{pu::tests::ServeHarness::UnreachableEndpoint{}};

  Page page(harness.Port());
  page.Run("hello");

  std::vector<boost::json::value> frames;
  for (;;) {
    const auto frame = page.Read(20000);
    if (!frame) break;
    frames.push_back(*frame);
    if (FrameType(*frame) == "error") break;
  }
  if (frames.empty()) {
    FAIL("no frames; endpoint_requests=" << harness.EndpointRequests());
    return;
  }
  CHECK(FrameType(frames.back()) == "error");
  // An unreachable provider is the upstream's fault: the frame says so in the status a
  // route would have answered.
  CHECK(boost::json::value_to<unsigned>(frames.back().at("payload").at("status")) == 502);

  const auto after = harness.Client().GetRaw("/api/session");
  CHECK(after.status == 200);

  page.Run("hello again");
  const auto next = page.Read(20000);
  REQUIRE(next.has_value());
}

TEST_CASE("A run streams the answer and ends with done", "[serve][ws]") {
  pu::tests::ServeHarness harness;
  Page page(harness.Port());

  page.Run("hello");
  const auto frames = page.ReadUntilEnd(10000);

  REQUIRE_FALSE(frames.empty());
  REQUIRE(FrameType(frames.back()) == "done");

  REQUIRE(BodyText(frames) == "OK");
}

TEST_CASE("Consecutive provider thinking blocks become separate page blocks", "[serve][ws]") {
  TwoReasoningBlocksEndpoint endpoint;
  pu::tests::ServeHarness harness("anthropic", 0, std::nullopt, {}, endpoint.Port());
  Page page(harness.Port());

  page.Run("hello");
  const auto frames = page.ReadUntilEnd(10000);

  REQUIRE_FALSE(frames.empty());
  INFO("last frame payload: " << boost::json::serialize(frames.back()));
  REQUIRE(FrameType(frames.back()) == "done");
  REQUIRE(BodyText(frames) == "OK");

  const auto starts = ReasoningStarts(frames);
  REQUIRE(starts.size() == 2);
  const std::string first_id = boost::json::value_to<std::string>(starts[0].at("payload").at("id"));
  const std::string second_id = boost::json::value_to<std::string>(starts[1].at("payload").at("id"));
  REQUIRE(first_id != second_id);
  CHECK(ReasoningText(frames, first_id) == "first");
  CHECK(ReasoningText(frames, second_id) == "second");
}

TEST_CASE("A tool called from reasoning is a peer of the reasoning block", "[serve][ws]") {
  ThinkingThenToolEndpoint endpoint;
  pu::tests::ServeHarness harness("anthropic", 0, std::nullopt, {"write_file"}, endpoint.Port());
  Page page(harness.Port());

  page.Run("hello");
  const auto frames = page.ReadUntilEnd(10000);

  REQUIRE_FALSE(frames.empty());
  INFO("last frame payload: " << boost::json::serialize(frames.back()));
  REQUIRE(FrameType(frames.back()) == "done");
  REQUIRE(BodyText(frames) == "OK");

  const auto tool_starts = ToolFrames(frames, "tool_start");
  REQUIRE(tool_starts.size() == 1);
  CHECK_FALSE(tool_starts[0].at("payload").as_object().contains("parent_id"));

  const auto tool_ends = ToolFrames(frames, "tool_end");
  REQUIRE(tool_ends.size() == 1);
  CHECK_FALSE(tool_ends[0].at("payload").as_object().contains("parent_id"));
}

TEST_CASE("An empty provider text boundary opens the next live text block", "[serve][ws]") {
  class EmptyTextBoundaryEndpoint : public pu::tests::FakeHttpServer {
   public:
    EmptyTextBoundaryEndpoint()
        : FakeHttpServer([](const http::request<http::string_body>& req) {
            http::response<http::string_body> res;
            if (req.target() != "/messages" || req.method() != http::verb::post) {
              res.result(http::status::not_found);
              res.prepare_payload();
              return res;
            }
            res.result(http::status::ok);
            res.set(http::field::content_type, "text/event-stream");
            res.body() =
                "event: message_start\n"
                "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-sonnet-4-20250514\","
                "\"usage\":{\"input_tokens\":1}}}\n\n"
                "event: content_block_start\n"
                "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                "event: content_block_delta\n"
                "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"first\"}}\n\n"
                "event: content_block_stop\n"
                "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
                "event: content_block_start\n"
                "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
                "event: content_block_delta\n"
                "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"second\"}}\n\n"
                "event: content_block_stop\n"
                "data: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
                "event: message_stop\n"
                "data: {\"type\":\"message_stop\"}\n\n";
            res.prepare_payload();
            return res;
          }) {}
  };

  EmptyTextBoundaryEndpoint endpoint;
  pu::tests::ServeHarness harness("anthropic", 0, std::nullopt, {}, endpoint.Port());
  Page page(harness.Port());
  page.Run("hello");
  const auto frames = page.ReadUntilEnd(10000);

  std::vector<std::string> texts;
  std::vector<std::string> ids;
  for (const auto& frame : frames) {
    if (FrameType(frame) != "block_delta") continue;
    const auto& payload = frame.at("payload").as_object();
    ids.push_back(boost::json::value_to<std::string>(payload.at("id")));
    texts.push_back(boost::json::value_to<std::string>(payload.at("text")));
  }
  REQUIRE(texts == std::vector<std::string>{"first", "second"});
  REQUIRE(ids.size() == 2);
  CHECK(ids[0] != ids[1]);
}

TEST_CASE("Live text blocks follow the provider order across a tool call", "[serve][ws]") {
  TextThenToolEndpoint endpoint;
  pu::tests::ServeHarness harness("anthropic", 0, std::nullopt, {"write_file"}, endpoint.Port());
  Page page(harness.Port());

  page.Run("hello");
  const auto frames = page.ReadUntilEnd(10000);

  REQUIRE_FALSE(frames.empty());
  INFO("last frame payload: " << boost::json::serialize(frames.back()));
  REQUIRE(FrameType(frames.back()) == "done");

  // The live frame order, not a by-id concatenation, is what the page renders
  // while the turn is in flight. Record each text block boundary and delta in
  // the order the frames arrived.
  struct TextEvent {
    std::string type;
    std::string id;
    std::string text;
  };
  std::vector<TextEvent> events;
  std::string open_text_id;
  for (const auto& frame : frames) {
    const std::string type = FrameType(frame);
    const boost::json::object* payload = frame.as_object().if_contains("payload") != nullptr
                                             ? &frame.at("payload").as_object()
                                             : nullptr;
    if (type == "block_start" && payload != nullptr &&
        boost::json::value_to<std::string>(payload->at("kind")) == "text") {
      open_text_id = boost::json::value_to<std::string>(payload->at("id"));
      events.push_back({"start", open_text_id, ""});
    } else if (type == "block_delta" && payload != nullptr && !open_text_id.empty() &&
               boost::json::value_to<std::string>(payload->at("id")) == open_text_id) {
      events.push_back({"delta", open_text_id, boost::json::value_to<std::string>(payload->at("text"))});
    } else if (type == "block_end" && payload != nullptr && !open_text_id.empty() &&
               boost::json::value_to<std::string>(payload->at("id")) == open_text_id) {
      events.push_back({"end", open_text_id, ""});
      open_text_id.clear();
    } else if (type == "tool_start") {
      events.push_back({"tool_start", "", ""});
    } else if (type == "tool_end") {
      events.push_back({"tool_end", "", ""});
    }
  }

  REQUIRE(events.size() == 8);
  CHECK(events[0].type == "start");
  CHECK(events[1].type == "delta");
  CHECK(events[1].text == "before");
  CHECK(events[2].type == "end");
  CHECK(events[3].type == "tool_start");
  CHECK(events[4].type == "tool_end");
  CHECK(events[5].type == "start");
  CHECK(events[6].type == "delta");
  CHECK(events[6].text == "after");
  CHECK(events[7].type == "end");
  CHECK(events[0].id != events[5].id);
}

TEST_CASE("A run reports the tokens the endpoint counted", "[serve][ws]") {
  pu::tests::FakeEndpoint::ReportUsage(4242, 77, 4319);
  pu::tests::ServeHarness harness;

  Page page(harness.Port());
  page.Run("hello");
  const auto frames = page.ReadUntilEnd(10000);

  const auto usage = std::find_if(frames.begin(), frames.end(), [](const boost::json::value& frame) {
    return FrameType(frame) == "usage";
  });
  REQUIRE(usage != frames.end());
  REQUIRE(usage->at("payload").at("prompt_tokens").as_int64() == 4242);
  REQUIRE(usage->at("payload").at("completion_tokens").as_int64() == 77);
  REQUIRE(usage->at("payload").at("total_tokens").as_int64() == 4319);

  REQUIRE(FrameType(frames.back()) == "done");
  // After usage comes block_end (closing the text block), then done
  REQUIRE(FrameType(*(usage + 1)) == "block_end");
  REQUIRE(FrameType(*(usage + 2)) == "done");

  pu::tests::FakeEndpoint::ReportUsage(1234, 56);
}

TEST_CASE("The frame a finished turn sends carries the total it is part of", "[serve][ws][usage]") {
  pu::tests::FakeEndpoint::ReportUsage(1000, 100, 1100);
  pu::tests::ServeHarness harness;
  Page page(harness.Port());

  page.Run("first");
  const auto first = page.ReadUntilEnd(10000);
  const auto first_usage =
      std::find_if(first.begin(), first.end(), [](const boost::json::value& frame) {
        return FrameType(frame) == "usage";
      });
  REQUIRE(first_usage != first.end());
  const boost::json::value& first_payload = first_usage->at("payload");
  REQUIRE(first_payload.as_object().contains("total"));
  CHECK(first_payload.at("total").at("turns").as_int64() == 1);
  CHECK(first_payload.at("total").at("prompt_tokens").as_int64() == 1000);
  CHECK(first_payload.at("total").at("completion_tokens").as_int64() == 100);
  CHECK(first_payload.at("total").at("total_tokens").as_int64() == 1100);

  page.Run("second");
  const auto second = page.ReadUntilEnd(10000);
  const auto second_usage =
      std::find_if(second.begin(), second.end(), [](const boost::json::value& frame) {
        return FrameType(frame) == "usage";
      });
  REQUIRE(second_usage != second.end());
  const boost::json::value& second_payload = second_usage->at("payload");
  CHECK(second_payload.at("total").at("turns").as_int64() == 2);
  CHECK(second_payload.at("total").at("prompt_tokens").as_int64() == 2000);
  CHECK(second_payload.at("total").at("total_tokens").as_int64() == 2200);

  pu::tests::FakeEndpoint::ReportUsage(1234, 56);
}

TEST_CASE("A turn is written the same way whether it just ended or is replayed",
          "[serve][ws][usage]") {
  pu::tests::FakeEndpoint::ReportUsage(3000, 120, 3120);
  pu::tests::ServeHarness harness;
  Page page(harness.Port());

  page.Run("hello");
  const auto frames = page.ReadUntilEnd(10000);
  const auto usage = std::find_if(frames.begin(), frames.end(), [](const boost::json::value& frame) {
    return FrameType(frame) == "usage";
  });
  REQUIRE(usage != frames.end());
  const boost::json::object& live = usage->at("payload").as_object();

  const boost::json::value history = boost::json::parse(harness.Client().Get("/api/history")).at("messages");
  REQUIRE(history.is_array());
  const boost::json::object* replayed = nullptr;
  for (const boost::json::value& item : history.as_array()) {
    if (item.as_object().contains("usage")) replayed = &item.at("usage").as_object();
  }
  REQUIRE(replayed != nullptr);

  for (const auto& field : *replayed) {
    const std::string key(field.key());
    INFO("key: " << key);
    REQUIRE(live.contains(key));
    CHECK(live.at(key) == field.value());
  }
  CHECK(live.contains("total"));
  CHECK_FALSE(replayed->contains("total"));

  pu::tests::FakeEndpoint::ReportUsage(1234, 56);
}

TEST_CASE("A second page is told the session is busy", "[serve][ws]") {
  pu::tests::ServeHarness harness;
  Page first(harness.Port());

  first.Run("mine");
  REQUIRE(FrameType(first.ReadUntilEnd(10000).back()) == "done");

  Page second(harness.Port());
  const auto refusal = second.Read(5000);
  REQUIRE(refusal.has_value());
  REQUIRE(FrameType(*refusal) == "busy");
  REQUIRE_FALSE(second.Read(5000).has_value());

  first.Run("still mine");
  const auto frames = first.ReadUntilEnd(10000);
  REQUIRE_FALSE(frames.empty());
  REQUIRE(FrameType(frames.back()) == "done");
}

TEST_CASE("A second page is told the session is busy even when both name a tab",
          "[serve][ws]") {
  pu::tests::ServeHarness harness;
  Page first(harness.Port(), "tab-a");

  first.Run("mine");
  REQUIRE(FrameType(first.ReadUntilEnd(10000).back()) == "done");

  Page second(harness.Port(), "tab-b");
  const auto refusal = second.Read(5000);
  REQUIRE(refusal.has_value());
  REQUIRE(FrameType(*refusal) == "busy");

  first.Run("still mine");
  const auto frames = first.ReadUntilEnd(10000);
  REQUIRE_FALSE(frames.empty());
  REQUIRE(FrameType(frames.back()) == "done");
}

TEST_CASE("The same page reconnecting takes the session back", "[serve][ws]") {
  pu::tests::ServeHarness harness;
  Page first(harness.Port(), "tab-a");

  first.Run("mine");
  REQUIRE(FrameType(first.ReadUntilEnd(10000).back()) == "done");

  Page reconnected(harness.Port(), "tab-a");
  reconnected.Run("mine again");
  const auto frames = reconnected.ReadUntilEnd(10000);
  REQUIRE_FALSE(frames.empty());
  REQUIRE(FrameType(frames.front()) != "busy");
  REQUIRE(FrameType(frames.back()) == "done");
}

TEST_CASE("A page that reopens its socket mid-turn keeps reading the turn", "[serve][ws]") {
  pu::tests::ServeHarness harness("ollama", 600);
  Page first(harness.Port(), "tab-a");

  first.Run("hello");
  WaitForTheTurnToReachTheEndpoint(harness);  // the answer is being held back

  Page reconnected(harness.Port(), "tab-a");
  const auto frames = reconnected.ReadUntilEnd(15000);

  REQUIRE_FALSE(frames.empty());
  REQUIRE(FrameType(frames.front()) != "busy");
  REQUIRE(FrameType(frames.front()) == "turn_snapshot");
  const boost::json::object& carried = frames.front().at("payload").as_object();
  CHECK_FALSE(boost::json::value_to<std::string>(carried.at("turn_id")).empty());
  CHECK_FALSE(carried.at("finished").as_bool());
  CHECK_FALSE(carried.if_contains("text"));
  CHECK(BodyText(frames) == "OK");
  REQUIRE(FrameType(frames.back()) == "done");
}

TEST_CASE("A page that goes away ends the turn and stores no reply", "[serve][ws]") {
  pu::tests::ServeHarness harness("ollama", 600);
  Page page(harness.Port());

  page.Run("hello");
  WaitForTheTurnToReachTheEndpoint(harness);  // the answer is being held back
  page.Abort();

  RequireOnlyTheQuestion(StoredConversation(harness), "hello");
}

TEST_CASE("A cancel ends the turn with done and keeps what already arrived", "[serve][ws]") {
  pu::tests::ServeHarness harness("ollama", 600);
  Page page(harness.Port());

  page.Run("hello");
  WaitForTheTurnToReachTheEndpoint(harness);
  page.Cancel();

  const auto frames = page.ReadUntilEnd(10000);
  REQUIRE_FALSE(frames.empty());
  REQUIRE(FrameType(frames.back()) == "done");
  for (const auto& frame : frames) {
    REQUIRE(FrameType(frame) != "error");
  }

  const auto history = StoredConversation(harness);
  REQUIRE(history.is_array());
  REQUIRE(history.as_array().size() == 2);
  REQUIRE(boost::json::value_to<std::string>(history.as_array()[0].at("role")) == "user");
  REQUIRE(boost::json::value_to<std::string>(history.as_array()[0].at("content")) == "hello");
  REQUIRE(boost::json::value_to<std::string>(history.as_array()[1].at("role")) == "assistant");
  const auto& blocks = history.as_array()[1].at("output_blocks").as_array();
  REQUIRE(blocks.size() == 1);
  REQUIRE(boost::json::value_to<std::string>(blocks.at(0).at("kind")) == "text");
  REQUIRE(boost::json::value_to<std::string>(blocks.at(0).at("text")) == "OK");
}
