// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "llm/payload_normalization.hpp"

#include <boost/json.hpp>

using namespace pu;

TEST_CASE("workbuddy payload normalization rewrites the fields the upstream reads", "[payload]") {
  boost::json::value request = boost::json::parse(R"({
    "model":"gpt-4o-mini",
    "max_completion_tokens":8,
    "tool_choice":{"type":"function","function":{"name":"search"}},
    "messages":[
      {"role":"developer","content":"be brief"},
      {"role":"user","content":[{"type":"text","text":"hi"},{"type":"reasoning_text","text":"secret"}]},
      {"role":"user","content":[{"type":"image_url","image_url":"https://x.test/a.png"}]}
    ]
  })");

  const auto body = llm::NormalizeChatPayload(request).as_object();

  CHECK(body.at("max_tokens") == 16);
  CHECK_FALSE(body.contains("max_completion_tokens"));
  CHECK(body.at("tool_choice") == "search");
  CHECK(body.at("stream_options").at("include_usage") == true);
  CHECK(body.at("messages").as_array()[0].at("role") == "system");
  CHECK(body.at("messages").as_array()[1].at("content").as_array().size() == 1);
  CHECK(body.at("messages").as_array()[2].at("content").as_array()[0]
            .at("image_url").at("url") == "https://x.test/a.png");
}

TEST_CASE("workbuddy payload normalization removes tool use when tool choice is none", "[payload]") {
  boost::json::value request = boost::json::parse(R"({
    "model":"m",
    "tool_choice":{"type":"none"},
    "tools":[{"type":"function"}]
  })");
  const auto body = llm::NormalizeChatPayload(request).as_object();
  CHECK_FALSE(body.contains("tool_choice"));
  CHECK_FALSE(body.contains("tools"));
}


TEST_CASE("workbuddy payload normalization merges adjacent tool calls", "[payload][tools]") {
  boost::json::value request = boost::json::parse(R"({
    "model":"m",
    "messages":[
      {"role":"user","content":"run both"},
      {"role":"assistant","content":null,"reasoning_content":"first","tool_calls":[
        {"id":"call_1","type":"function","function":{"name":"one","arguments":"{}"}}
      ]},
      {"role":"assistant","content":null,"reasoning_content":"second","tool_calls":[
        {"id":"call_2","type":"function","function":{"name":"two","arguments":"{}"}}
      ]},
      {"role":"tool","tool_call_id":"call_1","content":"one"},
      {"role":"tool","tool_call_id":"call_2","content":"two"},
      {"role":"user","content":"done"}
    ]
  })");

  const boost::json::value normalized = llm::NormalizeChatPayload(request);
  const auto& messages = normalized.at("messages").as_array();
  REQUIRE(messages.size() == 5);
  const auto& calls = messages[1].at("tool_calls").as_array();
  REQUIRE(calls.size() == 2);
  CHECK(calls[0].at("id") == "call_1");
  CHECK(calls[1].at("id") == "call_2");
  CHECK(messages[1].at("reasoning_content") == "first\nsecond");
  CHECK(messages[2].at("tool_call_id") == "call_1");
  CHECK(messages[3].at("tool_call_id") == "call_2");
}

TEST_CASE("workbuddy payload normalization moves non-tool messages behind results", "[payload][tools]") {
  boost::json::value request = boost::json::parse(R"({
    "model":"m",
    "messages":[
      {"role":"user","content":"run"},
      {"role":"assistant","content":null,"tool_calls":[
        {"id":"call_1","type":"function","function":{"name":"one","arguments":"{}"}}
      ]},
      {"role":"system","content":"a note"},
      {"role":"tool","tool_call_id":"call_1","content":"one"},
      {"role":"user","content":"done"}
    ]
  })");

  const boost::json::value normalized = llm::NormalizeChatPayload(request);
  const auto& messages = normalized.at("messages").as_array();
  REQUIRE(messages.size() == 5);
  CHECK(messages[1].at("role") == "assistant");
  CHECK(messages[2].at("role") == "tool");
  CHECK(messages[3].at("role") == "system");
}

TEST_CASE("workbuddy payload normalization removes orphan tool traffic", "[payload][tools]") {
  boost::json::value request = boost::json::parse(R"({
    "model":"m",
    "messages":[
      {"role":"user","content":"run"},
      {"role":"assistant","content":null,"tool_calls":[
        {"id":"call_1","type":"function","function":{"name":"one","arguments":"{}"}},
        {"id":"call_2","type":"function","function":{"name":"two","arguments":"{}"}},
        {"id":"call_3","type":"function","function":{"name":"","arguments":"{}"}}
      ]},
      {"role":"tool","tool_call_id":"call_1","content":"one"},
      {"role":"tool","tool_call_id":"call_3","content":"three"},
      {"role":"tool","tool_call_id":"orphan","content":"no call"}
    ]
  })");

  const boost::json::value normalized = llm::NormalizeChatPayload(request);
  const auto& messages = normalized.at("messages").as_array();
  REQUIRE(messages.size() == 3);
  const auto& calls = messages[1].at("tool_calls").as_array();
  REQUIRE(calls.size() == 1);
  CHECK(calls[0].at("id") == "call_1");
  CHECK(messages[2].at("tool_call_id") == "call_1");
}

TEST_CASE("workbuddy payload normalization drops an assistant message that held only reasoning", "[payload]") {
  boost::json::value request = boost::json::parse(R"({
    "model":"m",
    "messages":[
      {"role":"user","content":"hi"},
      {"role":"assistant","content":[{"type":"reasoning_text","text":"secret"}]},
      {"role":"user","content":"again"}
    ]
  })");
  const boost::json::value normalized = llm::NormalizeChatPayload(request);
  const auto& messages = normalized.at("messages").as_array();
  REQUIRE(messages.size() == 2);
  CHECK(messages[0].at("role") == "user");
  CHECK(messages[1].at("role") == "user");
}
