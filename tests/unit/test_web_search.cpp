// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <string>

#include "tests/mocks/mock_http_client.hpp"
#include "tools/tool.hpp"
#include "tools/web_search/web_search.hpp"

namespace {

using Args = boost::json::object;

}  // namespace

TEST_CASE("web_search names itself without a tool suffix", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);
  REQUIRE(tool.Name() == "web_search");
}

TEST_CASE("web_search schema requires only query", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  const boost::json::value schema = tool.ParametersSchema();
  const boost::json::object& properties = schema.at("properties").as_object();
  REQUIRE(properties.contains("query"));
  REQUIRE(properties.contains("freshness"));
  REQUIRE(properties.contains("allowed_domains"));
  REQUIRE(properties.contains("blocked_domains"));

  const boost::json::array& required = schema.at("required").as_array();
  REQUIRE(required.size() == 1);
  REQUIRE(boost::json::value_to<std::string>(required[0]) == "query");
}

TEST_CASE("web_search rejects empty and short queries", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  pu::ToolContext ctx;
  REQUIRE(tool.Execute(boost::json::object{{"query", ""}}, ctx).find("cannot be empty") !=
          std::string::npos);
  REQUIRE(tool.Execute(boost::json::object{{"query", " "}}, ctx).find("cannot be empty") !=
          std::string::npos);
  REQUIRE(tool.Execute(boost::json::object{{"query", "a"}}, ctx).find("at least 2") !=
          std::string::npos);
}

TEST_CASE("web_search rejects invalid freshness", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  pu::ToolContext ctx;
  for (const char* bad : {"x", "d0", "d31", "m0", "m13", "y0", "y6", "dd", "1d"}) {
    REQUIRE(tool.Execute(boost::json::object{{"query", "hello"}, {"freshness", bad}}, ctx)
                .find("freshness must be") != std::string::npos);
  }
}

TEST_CASE("web_search sends the search request with bearer auth", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  http->simulated_status = 200;
  http->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string body =
        "{\"provider\":\"workbuddy\",\"results\":[{\"title\":\"T\",\"url\":\"https://example.com\","
        "\"snippet\":\"S\"}],\"total_results\":1,\"response_time_ms\":100}";
    write_cb(const_cast<char*>(body.data()), body.size());
  };
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  pu::ToolContext ctx;
  const std::string result =
      tool.Execute(boost::json::object{{"query", "hello world"}, {"freshness", "d"}}, ctx);

  REQUIRE(http->last_url == "https://example.com/v2/search");
  REQUIRE(http->last_method == pu::http::HttpMethod::kPost);
  bool has_bearer = false;
  for (const std::string& h : http->last_headers) {
    if (h == "Authorization: Bearer secret") has_bearer = true;
  }
  REQUIRE(has_bearer);

  const boost::json::object body = boost::json::parse(http->last_body).as_object();
  REQUIRE(boost::json::value_to<std::string>(body.at("query")) == "hello world");
  REQUIRE(body.at("type").as_string() == "text2text");
  REQUIRE(body.at("max_results").as_int64() == 5);
  REQUIRE(boost::json::value_to<std::string>(body.at("freshness")) == "d");

  REQUIRE(result.find("# Search Results for") != std::string::npos);
  REQUIRE(result.find("## 1. [T](https://example.com)") != std::string::npos);
  REQUIRE(result.find("S") != std::string::npos);
  REQUIRE(result.find("**URL:** https://example.com") != std::string::npos);
}

TEST_CASE("web_search blocked_domains become -site: in the query", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  http->simulated_status = 200;
  http->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string body = "{\"results\":[]}";
    write_cb(const_cast<char*>(body.data()), body.size());
  };
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  pu::ToolContext ctx;
  tool.Execute(boost::json::object{{"query", "hello"},
                                   {"blocked_domains", boost::json::array{"evil.com", "bad.net"}}},
               ctx);

  const boost::json::object body = boost::json::parse(http->last_body).as_object();
  REQUIRE(boost::json::value_to<std::string>(body.at("query")) ==
          "hello -site:evil.com -site:bad.net");
}

TEST_CASE("web_search cleans results: empty title, unsafe urls dropped", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  http->simulated_status = 200;
  http->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string body =
        "{\"results\":["
        "{\"title\":\"\",\"url\":\"https://good.com\",\"snippet\":\"good\"},"
        "{\"title\":\"Bad\",\"url\":\"ftp://evil.com\",\"snippet\":\"bad\"},"
        "{\"title\":\"Also Bad\",\"url\":\"not a url\",\"snippet\":\"also bad\"},"
        "{\"title\":\"OK\",\"url\":\"https://ok.com\",\"snippet\":\"ok\","
        "\"favicon\":\"javascript:x()\"}]}";
    write_cb(const_cast<char*>(body.data()), body.size());
  };
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  pu::ToolContext ctx;
  const std::string result =
      tool.Execute(boost::json::object{{"query", "hello"}}, ctx);

  REQUIRE(result.find("Untitled") != std::string::npos);
  REQUIRE(result.find("https://good.com") != std::string::npos);
  REQUIRE(result.find("good") != std::string::npos);
  REQUIRE(result.find("Bad") == std::string::npos);
  REQUIRE(result.find("Also Bad") == std::string::npos);
  REQUIRE(result.find("https://ok.com") != std::string::npos);
  REQUIRE(result.find("javascript:") == std::string::npos);
}

TEST_CASE("web_search reports no safe results when all are filtered", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  http->simulated_status = 200;
  http->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string body = "{\"results\":[{\"title\":\"X\",\"url\":\"ftp://evil.com\"}]}";
    write_cb(const_cast<char*>(body.data()), body.size());
  };
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  pu::ToolContext ctx;
  const std::string result = tool.Execute(boost::json::object{{"query", "hello"}}, ctx);

  REQUIRE(result.find("No safe search results found") != std::string::npos);
}

TEST_CASE("web_search reports no results when the endpoint returns none", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  http->simulated_status = 200;
  http->simulate_response = [](const std::string&, const std::string&,
                               const std::vector<std::string>&,
                               std::function<size_t(char*, size_t)> write_cb) {
    const std::string body = "{\"results\":[]}";
    write_cb(const_cast<char*>(body.data()), body.size());
  };
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  pu::ToolContext ctx;
  const std::string result = tool.Execute(boost::json::object{{"query", "hello"}}, ctx);

  REQUIRE(result.find("No search results found") != std::string::npos);
}

TEST_CASE("web_search reports a non-2xx as an error", "[web_search]") {
  auto http = std::make_shared<pu::tests::MockHttpClient>();
  http->simulated_status = 502;
  pu::tools::WebSearchTool tool("https://example.com/v2", "/search", "secret", http);

  pu::ToolContext ctx;
  const std::string result = tool.Execute(boost::json::object{{"query", "hello"}}, ctx);

  REQUIRE(result.find("server answered 502") != std::string::npos);
}
