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
