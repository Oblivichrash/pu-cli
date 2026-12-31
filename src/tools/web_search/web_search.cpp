// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/tool_result.hpp"
#include "tools/web_search/web_search.hpp"

#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"


#include <algorithm>
#include <chrono>
#include <cctype>
#include <string>
#include <system_error>
#include <utility>

namespace pu::tools {

namespace {

constexpr int kMaxResults = 5;

// The official freshness values: d, d1-d30, m, m1-m12, y, y1-y5.
bool ValidFreshness(std::string_view freshness) {
  if (freshness.empty()) return true;
  if (freshness == "d" || freshness == "m" || freshness == "y") return true;
  if (freshness.size() >= 2) {
    const char kind = freshness[0];
    if ((kind == 'd' || kind == 'm' || kind == 'y') && freshness[1] >= '1' &&
        freshness[1] <= '9') {
      const std::string_view digits = freshness.substr(1);
      for (const char c : digits) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
      }
      if (kind == 'd') {
        const int days = std::stoi(std::string(digits));
        return days >= 1 && days <= 30;
      }
      if (kind == 'm') {
        const int months = std::stoi(std::string(digits));
        return months >= 1 && months <= 12;
      }
      if (kind == 'y') {
        const int years = std::stoi(std::string(digits));
        return years >= 1 && years <= 5;
      }
    }
  }
  return false;
}

// httpURL reports whether s parses as an http or https URL with a host name.
bool HttpUrl(std::string_view s) {
  const std::size_t scheme_end = s.find("://");
  if (scheme_end == std::string_view::npos) return false;
  const std::string_view scheme = s.substr(0, scheme_end);
  if (scheme != "http" && scheme != "https") return false;
  const std::size_t authority_begin = scheme_end + 3;
  const std::size_t authority_end = s.find_first_of("/?#", authority_begin);
  const std::string_view authority = s.substr(
      authority_begin,
      authority_end == std::string_view::npos ? std::string_view::npos
                                              : authority_end - authority_begin);
  if (authority.empty()) return false;
  const std::size_t colon = authority.find(':');
  const std::string_view host = colon == std::string_view::npos ? authority : authority.substr(0, colon);
  return !host.empty();
}

std::string Trimmed(const std::string& s) {
  const std::size_t first = s.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return "";
  const std::size_t last = s.find_last_not_of(" \t\r\n");
  return s.substr(first, last - first + 1);
}

struct SearchResult {
  std::string title;
  std::string url;
  std::string snippet;
  std::string site;
  std::string favicon;
};

// Escapes a string for safe placement inside Markdown inline text.
std::string EscapeMarkdown(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '`': out += "\\`"; break;
      case '*': out += "\\*"; break;
      case '_': out += "\\_"; break;
      case '{': out += "\\{"; break;
      case '}': out += "\\}"; break;
      case '[': out += "\\["; break;
      case ']': out += "\\]"; break;
      case '(': out += "\\("; break;
      case ')': out += "\\)"; break;
      case '#': out += "\\#"; break;
      case '+': out += "\\+"; break;
      case '-': out += "\\-"; break;
      case '.': out += "\\."; break;
      case '!': out += "\\!"; break;
      case '|': out += "\\|"; break;
      default: out.push_back(c); break;
    }
  }
  return out;
}

std::string FormatResults(const std::string& query,
                          const std::vector<SearchResult>& results,
                          bool filtered) {
  if (results.empty()) {
    return filtered ? "No safe search results found for query: \"" + EscapeMarkdown(query) + "\""
                    : "No search results found for query: \"" + EscapeMarkdown(query) + "\"";
  }

  std::string out = "# Search Results for \"" + EscapeMarkdown(query) + "\"\n\n";
  for (std::size_t i = 0; i < results.size(); ++i) {
    if (i > 0) out += "\n\n";
    const SearchResult& r = results[i];
    const std::string title = r.title.empty() ? "Untitled" : r.title;
    out += "## " + std::to_string(i + 1) + ". [" + EscapeMarkdown(title) + "](" + r.url + ")\n\n";
    if (!r.snippet.empty()) out += EscapeMarkdown(r.snippet) + "\n\n";
    out += "**URL:** " + r.url + "\n\n---\n";
  }

  const std::string plural = results.size() == 1 ? "" : "s";
  out += "\n\n*Found " + std::to_string(results.size()) + " result" + plural +
         " • Search performed on " + std::string(__DATE__) + "*";
  return out;
}

}  // namespace

WebSearchTool::WebSearchTool(std::string address, std::string path, std::string api_key,
                             std::shared_ptr<pu::http::HttpClient> http)
    : address_(std::move(address)),
      path_(std::move(path)),
      api_key_(std::move(api_key)),
      http_(std::move(http)) {}

std::string WebSearchTool::Name() const { return "web_search"; }

std::string WebSearchTool::Description() const {
  return "Search the web for a query and return results as Markdown. `query` is the search "
         "string (at least 2 characters). `freshness` limits results by time: `d`, `d1`-`d30`, "
         "`m`, `m1`-`m12`, `y`, `y1`-`y5`, or empty for no limit. `allowed_domains` restricts "
         "results to those domains; `blocked_domains` excludes them.";
}

boost::json::value WebSearchTool::ParametersSchema() const {
  return boost::json::object{
      {"type", "object"},
      {"properties",
       boost::json::object{
           {"query",
            boost::json::object{
                {"type", "string"},
                {"description", "The search query, at least 2 characters."},
            }},
           {"freshness",
            boost::json::object{
                {"type", "string"},
                {"description",
                 "Time range: `d`, `d1`-`d30`, `m`, `m1`-`m12`, `y`, `y1`-`y5`, or empty."},
            }},
           {"allowed_domains",
            boost::json::object{
                {"type", "array"},
                {"description", "Only return results from these domains."},
                {"items", boost::json::object{{"type", "string"}}},
            }},
           {"blocked_domains",
            boost::json::object{
                {"type", "array"},
                {"description", "Exclude results from these domains."},
                {"items", boost::json::object{{"type", "string"}}},
            }},
       }},
      {"required", boost::json::array{"query"}},
  };
}

std::string WebSearchTool::Execute(const boost::json::value& args, pu::ToolContext& /*ctx*/) {
  if (!args.is_object()) {
    return MakeToolRefusal("web_search expects a JSON object");
  }

  const boost::json::object& obj = args.as_object();
  const std::string query = Trimmed(json::ValueOrDefault<std::string>(obj, "query", ""));
  if (query.empty()) {
    return MakeToolRefusal("the 'query' parameter cannot be empty");
  }
  if (query.size() < 2) {
    return MakeToolRefusal("the 'query' parameter must be at least 2 characters long");
  }

  const std::string freshness =
      json::ValueOrDefault<std::string>(obj, "freshness", "");
  if (!ValidFreshness(freshness)) {
    return MakeToolRefusal("freshness must be d or d1-d30, m or m1-m12, or y or y1-y5");
  }

  std::string full_query = query;
  if (const boost::json::value* blocked = obj.if_contains("blocked_domains");
      blocked != nullptr && blocked->is_array()) {
    for (const boost::json::value& domain : blocked->get_array()) {
      if (domain.is_string() && !domain.as_string().empty()) {
        full_query += " -site:" + std::string(domain.as_string());
      }
    }
  }

  boost::json::array allowed;
  if (const boost::json::value* allowed_val = obj.if_contains("allowed_domains");
      allowed_val != nullptr && allowed_val->is_array()) {
    allowed = allowed_val->get_array();
  }

  boost::json::object body;
  body["query"] = full_query;
  body["type"] = "text2text";
  body["max_results"] = kMaxResults;
  if (!allowed.empty()) body["allowed_domains"] = allowed;
  if (!freshness.empty()) body["freshness"] = freshness;

  const std::string url = address_ + path_;
  std::vector<std::string> headers{
      "Accept: application/json",
      "Content-Type: application/json;charset=UTF-8",
      "Authorization: Bearer " + api_key_,
  };

  std::string raw;
  const unsigned status =
      http_->PostStream(url, boost::json::serialize(body), headers,
                        [&raw](char* data, size_t total) -> size_t {
                          raw.append(data, total);
                          return total;
                        },
                        CancellationToken::None());

  if (status < 200 || status >= 300) {
    return MakeToolRefusal("web search failed: the server answered " +
                       std::to_string(status) + (raw.empty() ? "" : ": " + raw));
  }

  const std::optional<boost::json::value> parsed = json::TryParse(raw);
  if (!parsed || !parsed->is_object()) {
    return MakeToolRefusal("web search returned an unreadable response");
  }

  const boost::json::object* top = parsed->if_object();
  std::vector<SearchResult> results;
  bool filtered = false;

  const boost::json::array* items =
      top->contains("results") ? top->at("results").if_array() : nullptr;
  if (items != nullptr) {
    for (const boost::json::value& item : *items) {
      if (!item.is_object()) continue;
      const boost::json::object& r = item.as_object();
      SearchResult res;
      res.title = json::ValueOrDefault<std::string>(r, "title", "");
      res.url = json::ValueOrDefault<std::string>(r, "url", "");
      res.snippet = json::ValueOrDefault<std::string>(r, "snippet", "");
      res.site = json::ValueOrDefault<std::string>(r, "site", "");
      res.favicon = json::ValueOrDefault<std::string>(r, "favicon", "");

      if (res.title.empty()) res.title = "Untitled";
      if (!res.url.empty() && !HttpUrl(res.url)) continue;
      if (!res.favicon.empty() && !HttpUrl(res.favicon)) res.favicon = "";

      results.push_back(std::move(res));
    }
  }

  if (items != nullptr && results.size() != items->size()) {
    filtered = results.empty();
  }

  return MakeToolResultJson(true, FormatResults(query, results, filtered), "", 0);
}
}  // namespace pu::tools
