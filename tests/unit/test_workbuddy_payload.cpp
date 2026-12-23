// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "products/workbuddy/payload.hpp"

#include <boost/json.hpp>

using namespace pu;

TEST_CASE("WorkBuddy request normalization applies the upstream token floor", "[workbuddy][payload]") {
  boost::json::value request = boost::json::parse(R"({
    "model":"gpt-4o-mini",
    "max_tokens":8
  })");

  products::NormalizeWorkBuddyRequest(request);

  CHECK(request.at("max_tokens") == 16);
}

TEST_CASE("WorkBuddy request normalization leaves another model's token cap alone",
          "[workbuddy][payload]") {
  boost::json::value request = boost::json::parse(R"({
    "model":"deepseek-v4-flash",
    "max_tokens":8
  })");

  products::NormalizeWorkBuddyRequest(request);

  CHECK(request.at("max_tokens") == 8);
}

TEST_CASE("WorkBuddy request normalization merges adjacent tool calls", "[workbuddy][payload][tools]") {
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

  products::NormalizeWorkBuddyRequest(request);

  const auto& messages = request.at("messages").as_array();
  REQUIRE(messages.size() == 5);
  const auto& calls = messages[1].at("tool_calls").as_array();
  REQUIRE(calls.size() == 2);
  CHECK(calls[0].at("id") == "call_1");
  CHECK(calls[1].at("id") == "call_2");
  CHECK(messages[1].at("reasoning_content") == "first\nsecond");
  CHECK(messages[2].at("tool_call_id") == "call_1");
  CHECK(messages[3].at("tool_call_id") == "call_2");
}

TEST_CASE("WorkBuddy request normalization moves non-tool messages behind results",
          "[workbuddy][payload][tools]") {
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

  products::NormalizeWorkBuddyRequest(request);

  const auto& messages = request.at("messages").as_array();
  REQUIRE(messages.size() == 5);
  CHECK(messages[1].at("role") == "assistant");
  CHECK(messages[2].at("role") == "tool");
  CHECK(messages[3].at("role") == "system");
}

TEST_CASE("WorkBuddy request normalization removes orphan tool traffic",
          "[workbuddy][payload][tools]") {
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

  products::NormalizeWorkBuddyRequest(request);

  const auto& messages = request.at("messages").as_array();
  REQUIRE(messages.size() == 3);
  const auto& calls = messages[1].at("tool_calls").as_array();
  REQUIRE(calls.size() == 1);
  CHECK(calls[0].at("id") == "call_1");
  CHECK(messages[2].at("tool_call_id") == "call_1");
}
