// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;

const fs::path kSourceDir{PU_SOURCE_DIR};

std::string ReadFile(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  INFO("reading " << path.lexically_relative(kSourceDir).string());
  if (!file.is_open()) return {};
  return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

std::vector<std::string> LocalPageScripts(const std::string& html) {
  static const std::regex kScript{R"x(<script\s+src="([^"]+)"\s*>)x"};
  std::vector<std::string> scripts;
  for (std::sregex_iterator it(html.begin(), html.end(), kScript), end; it != end; ++it) {
    const std::string src = (*it)[1].str();
    if (src.rfind("http://", 0) != 0 && src.rfind("https://", 0) != 0) scripts.push_back(src);
  }
  return scripts;
}

bool DefinesSymbol(const std::string& text, const std::string& symbol) {
  return text.find("function " + symbol + "(") != std::string::npos ||
         text.find("const " + symbol + " =") != std::string::npos ||
         text.find("class " + symbol + " ") != std::string::npos;
}

std::vector<std::string> CmakeSources(const std::string& text) {
  std::vector<std::string> sources;
  std::istringstream input(text);
  std::string line;
  while (std::getline(input, line)) {
    const std::size_t comment = line.find('#');
    if (comment != std::string::npos) line.erase(comment);
    std::size_t begin = 0;
    while ((begin = line.find("unit/", begin)) != std::string::npos) {
      std::string source = line.substr(begin);
      const std::size_t end = source.find_first_of(" \t\r\n\"')");
      if (end != std::string::npos) source.erase(end);
      if (!source.empty()) sources.push_back(source);
      begin += 5;
    }
  }
  return sources;
}

}  // namespace

TEST_CASE("every unit test source is registered with pu_tests", "[rules][tests]") {
  const fs::path tests = kSourceDir / "tests";
  std::vector<fs::path> sources;
  for (const auto& entry : fs::directory_iterator(tests / "unit")) {
    if (!entry.is_regular_file() || entry.path().filename().string().rfind("test_", 0) != 0 ||
        entry.path().extension() != ".cpp") {
      continue;
    }
    sources.push_back(entry.path());
  }
  REQUIRE_FALSE(sources.empty());

  const std::string cmake = ReadFile(tests / "CMakeLists.txt");
  const std::vector<std::string> registered = CmakeSources(cmake);
  std::vector<std::string> missing;
  for (const fs::path& path : sources) {
    const std::string name = "unit/" + path.filename().string();
    if (std::find(registered.begin(), registered.end(), name) == registered.end()) {
      missing.push_back(name);
    }
  }

  INFO("unregistered test sources: " << [&] {
    std::string joined;
    for (const std::string& name : missing) joined += name + " ";
    return joined;
  }());
  CHECK(missing.empty());
}

TEST_CASE("implementation-only headers do not live under include/pu", "[rules][layout]") {
  const fs::path include = kSourceDir / "include" / "pu";
  const fs::path src = kSourceDir / "src";
  std::vector<std::string> shadowed;
  for (const auto& entry : fs::recursive_directory_iterator(include)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".hpp") continue;
    const std::string relative = entry.path().lexically_relative(include).generic_string();
    const fs::path implementation = src / relative;
    if (fs::exists(implementation)) shadowed.push_back(relative);
  }
  INFO("headers present in both include/pu and src: " << [&] {
    std::string joined;
    for (const std::string& name : shadowed) joined += name + " ";
    return joined;
  }());
  CHECK(shadowed.empty());
}

TEST_CASE("every document is named by the index or by a document that links to it",
          "[rules][docs]") {
  const fs::path docs = kSourceDir / "docs";

  std::vector<fs::path> documents;
  for (const auto& entry : fs::recursive_directory_iterator(docs)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".md") continue;
    documents.push_back(entry.path());
  }
  REQUIRE_FALSE(documents.empty());

  std::vector<std::pair<fs::path, std::string>> corpus;
  for (const char* name : {"README.md", "CONTRIBUTING.md"}) {
    const fs::path path = kSourceDir / name;
    if (fs::exists(path)) corpus.emplace_back(path, ReadFile(path));
  }
  for (const fs::path& path : documents) corpus.emplace_back(path, ReadFile(path));

  std::vector<std::string> orphans;
  for (const fs::path& path : documents) {
    const std::string name = path.filename().string();
    const bool named = std::any_of(corpus.begin(), corpus.end(), [&](const auto& entry) {
      return entry.first != path && entry.second.find(name) != std::string::npos;
    });
    if (!named) orphans.push_back(path.lexically_relative(kSourceDir).string());
  }

  INFO("orphans: " << [&] {
    std::string joined;
    for (const std::string& name : orphans) joined += name + " ";
    return joined;
  }());
  CHECK(orphans.empty());
}

TEST_CASE("no source, document or page carries a terminal escape sequence", "[rules][text]") {
  const fs::path root = kSourceDir;
  const std::set<std::string> extensions{".md", ".cpp", ".hpp", ".js", ".css", ".html"};

  const std::set<std::string> owned{"docs", "include", "src", "tests", "web", "cmake",
                                    ".github"};
  std::vector<std::string> offenders;
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    const fs::path relative = entry.path().lexically_relative(root);
    if (relative.empty()) continue;
    const std::string top = relative.begin()->string();
    const bool at_top = std::next(relative.begin()) == relative.end();
    if (!at_top && owned.count(top) == 0) continue;

    if (!entry.is_regular_file()) continue;
    const std::string ext = entry.path().extension().string();
    if (extensions.count(ext) == 0) continue;

    const std::string text = ReadFile(entry.path());
    for (std::size_t i = 0; i < text.size(); ++i) {
      const auto c = static_cast<unsigned char>(text[i]);
      if (c != 0x1b && (c >= 0x20 || c == '\t' || c == '\n' || c == '\r')) continue;
      offenders.push_back(relative.string() + " at byte " + std::to_string(i));
      break;
    }
  }

  INFO("files carrying control characters: " << [&] {
    std::string joined;
    for (const std::string& name : offenders) joined += name + "; ";
    return joined;
  }());
  CHECK(offenders.empty());
}


TEST_CASE("every implementation source is named by a CMake target", "[rules][cmake]") {
  std::string cmake_text;
  for (const auto& entry : fs::recursive_directory_iterator(kSourceDir)) {
    if (!entry.is_regular_file() || entry.path().filename() != "CMakeLists.txt") continue;
    cmake_text += ReadFile(entry.path());
    cmake_text += '\n';
  }

  std::vector<std::string> missing;
  for (const auto& entry : fs::recursive_directory_iterator(kSourceDir / "src")) {
    if (!entry.is_regular_file() || entry.path().extension() != ".cpp") continue;
    const std::string filename = entry.path().filename().string();
    const fs::path local_cmake = entry.path().parent_path() / "CMakeLists.txt";
    const std::string listed = fs::exists(local_cmake) ? ReadFile(local_cmake) : cmake_text;
    if (listed.find(filename) == std::string::npos) {
      missing.push_back(entry.path().lexically_relative(kSourceDir).generic_string());
    }
  }

  INFO("sources missing from CMake: " << [&] {
    std::string joined;
    for (const std::string& name : missing) joined += name + "; ";
    return joined;
  }());
  CHECK(missing.empty());
}


TEST_CASE("modules link only the modules the layout declares", "[rules][modules]") {
  // The edge table in docs/layout.md. A module may reach down the graph and
  // nowhere else; the linker enforces the edges, so this asserts the table and
  // the CMake files still agree, which is what a reader trusts.
  const std::map<std::string, std::set<std::string>> kAllowed{
      {"pu_core", {}},
      {"pu_product_registry", {"pu_core"}},
      {"pu_llm", {"pu_core", "pu_product_registry"}},
      {"pu_config", {"pu_product_registry", "pu_core"}},
      {"pu_session", {"pu_config", "pu_llm", "pu_product_registry", "pu_core"}},
      {"pu_mcp", {"pu_core", "pu_config"}},
      {"pu_tool_web_search", {"pu_core"}},
      {"pu_tool_voice", {"pu_core", "pu_llm", "pu_config"}},
      {"pu_tools",
       {"pu_session", "pu_config", "pu_tool_web_search", "pu_tool_voice", "pu_core"}},
      {"pu_runtime", {"pu_session", "pu_mcp", "pu_tools", "pu_core"}},
      {"pu_app", {"pu_runtime", "pu_tools", "pu_core"}},
      {"pu_serve", {"pu_runtime", "pu_llm", "pu_product_registry", "pu_core"}},
      {"pu_cli", {"pu_serve", "pu_app", "pu_core"}},
  };

  const std::regex kTargetLink{R"(target_link_libraries\((\w+)\s+([^)]*)\))"};
  const std::regex kPublic{R"(\b(PUBLIC|INTERFACE)\b)"};
  const std::regex kTarget{R"(\b(pu_[a-z_0-9]+)\b)"};

  std::vector<std::string> undeclared;
  for (const auto& entry : fs::recursive_directory_iterator(kSourceDir / "src")) {
    if (!entry.is_regular_file() || entry.path().filename() != "CMakeLists.txt") continue;
    const std::string text = ReadFile(entry.path());
    for (std::sregex_iterator it(text.begin(), text.end(), kTargetLink), end; it != end; ++it) {
      const std::string linker = (*it)[1].str();
      if (linker.starts_with("pu_product_")) continue;  // one library per product
      if (linker == "pu_public_headers") continue;      // an interface target
      const auto allowed = kAllowed.find(linker);
      INFO("module " << linker << " is not in the layout edge table");
      REQUIRE(allowed != kAllowed.end());
      std::string rest = (*it)[2].str();
      // Private links are implementation details; only the public closure is
      // the contract a module above may rely on.
      std::smatch scope;
      if (!std::regex_search(rest, scope, kPublic)) continue;
      rest = rest.substr(static_cast<std::size_t>(scope.position()));
      for (std::sregex_iterator t(rest.begin(), rest.end(), kTarget), tend; t != tend; ++t) {
        const std::string target = (*t)[1].str();
        if (target == linker || target.starts_with("pu_product_")) continue;
        if (target == "pu_public_headers") continue;  // an interface target
        if (allowed->second.count(target) == 0) {
          undeclared.push_back(linker + " -> " + target);
        }
      }
    }
  }

  INFO("undeclared module edges: " << [&] {
    std::string joined;
    for (const std::string& name : undeclared) joined += name + "; ";
    return joined;
  }());
  CHECK(undeclared.empty());
}

TEST_CASE("an include of a module header names a module the file's target links",
          "[rules][modules]") {
  // core/ is the leaf every module may read, so an include of it is never an
  // upward edge. Anything else must be a module the including target links.
  const std::regex kInclude{R"(#include\s+"pu/([a-z_]+)/)"};
  const std::regex kTargetLink{R"(target_link_libraries\((\w+)\s+([^)]*)\))"};
  const std::regex kTarget{R"(\b(pu_[a-z_0-9]+)\b)"};

  std::vector<std::string> offenders;
  for (const auto& entry : fs::recursive_directory_iterator(kSourceDir / "src")) {
    if (!entry.is_regular_file()) continue;
    if (entry.path().extension() != ".cpp" && entry.path().extension() != ".hpp") continue;
    const std::string text = ReadFile(entry.path());

    // The module a file belongs to is the one whose CMake lists it.
    fs::path owner_dir = entry.path().parent_path();
    std::string owner;
    while (owner_dir != kSourceDir && owner.empty()) {
      const fs::path cmake = owner_dir / "CMakeLists.txt";
      if (fs::exists(cmake)) {
        const std::string listing = ReadFile(cmake);
        if (listing.find(entry.path().filename().string()) != std::string::npos) owner = ReadFile(cmake);
      }
      owner_dir = owner_dir.parent_path();
    }
    if (owner.empty()) continue;
    std::smatch declared;
    REQUIRE(std::regex_search(owner, declared, kTarget));
    const std::string linker = declared[1].str();
    // A module may read what it links and, transitively, what those link:
    // PUBLIC links are a closure, and a header a module already reaches through
    // its own dependencies is not an upward edge.
    std::map<std::string, std::set<std::string>> edges;
    for (const auto& other : fs::recursive_directory_iterator(kSourceDir / "src")) {
      if (!other.is_regular_file() || other.path().filename() != "CMakeLists.txt") continue;
      const std::string listing = ReadFile(other.path());
      for (std::sregex_iterator it(listing.begin(), listing.end(), kTargetLink), end; it != end; ++it) {
        const std::string linked = (*it)[2].str();
        for (std::sregex_iterator t(linked.begin(), linked.end(), kTarget), tend; t != tend; ++t) {
          if ((*t)[1].str() == "pu_public_headers") continue;
          edges[(*it)[1].str()].insert((*t)[1].str());
        }
      }
    }
    std::set<std::string> reachable;
    std::vector<std::string> frontier{linker};
    while (!frontier.empty()) {
      const std::string current = frontier.back();
      frontier.pop_back();
      for (const std::string& next : edges[current]) {
        if (reachable.insert(next).second) frontier.push_back(next);
      }
    }
    reachable.insert(linker);

    const std::string relative = entry.path().lexically_relative(kSourceDir).generic_string();
    for (std::sregex_iterator it(text.begin(), text.end(), kInclude), end; it != end; ++it) {
      const std::string module = (*it)[1].str();
      // core/ is the leaf: every module may read it, so an include of it is
      // never an upward edge. products/ and llm/ are one static library each
      // plus the registry.
      if (module == "core") continue;
      const std::string linked =
          module == "products" ? "pu_product_registry" : "pu_" + module;
      if (reachable.count(linked) == 0) {
        offenders.push_back(relative + " includes pu/" + module + "/ without linking " +
                            linked);
      }
    }
  }

  INFO("upward includes: " << [&] {
    std::string joined;
    for (const std::string& name : offenders) joined += name + "; ";
    return joined;
  }());
  CHECK(offenders.empty());
}

TEST_CASE("product facts do not leak into shared protocol code", "[rules][products]") {
  const std::regex kProductBranch{R"(ProductId::k[A-Z]\w+)"};
  const std::regex kProductAddress{
      R"(https?://(api\.openai|api\.anthropic|api\.deepseek|integrate\.api\.nvidia|www\.workbuddy|localhost:11434|127.0.0.1:9931))"};
  std::vector<std::string> offenders;
  for (const auto& entry : fs::recursive_directory_iterator(kSourceDir / "src")) {
    const fs::path relative = entry.path().lexically_relative(kSourceDir);
    if (relative.generic_string().starts_with("src/products/")) continue;
    if (!entry.is_regular_file() || entry.path().extension() != ".cpp") continue;
    const std::string text = ReadFile(entry.path());
    if (std::regex_search(text, kProductBranch) || std::regex_search(text, kProductAddress)) {
      offenders.push_back(relative.generic_string());
    }
  }

  INFO("shared code carrying product facts: " << [&] {
    std::string joined;
    for (const std::string& name : offenders) joined += name + "; ";
    return joined;
  }());
  CHECK(offenders.empty());
}

TEST_CASE("every relative link in a document resolves from the document that carries it",
          "[rules][docs]") {
  const fs::path docs = kSourceDir / "docs";

  std::vector<fs::path> documents;
  for (const auto& entry : fs::recursive_directory_iterator(docs)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".md") continue;
    documents.push_back(entry.path());
  }
  for (const char* name : {"README.md", "CONTRIBUTING.md"}) {
    const fs::path path = kSourceDir / name;
    if (fs::exists(path)) documents.push_back(path);
  }
  REQUIRE_FALSE(documents.empty());

  static const std::regex kLink{R"x(\]\(([^)\s]+)\))x"};
  std::vector<std::string> broken;
  for (const fs::path& path : documents) {
    const std::string text = ReadFile(path);
    for (std::sregex_iterator it(text.begin(), text.end(), kLink), end; it != end; ++it) {
      const std::string target = (*it)[1].str();
      if (target.empty() || target.front() == '#') continue;
      if (target.rfind("http://", 0) == 0 || target.rfind("https://", 0) == 0 ||
          target.rfind("mailto:", 0) == 0) {
        continue;
      }
      const std::size_t fragment = target.find('#');
      const std::string file = fragment == std::string::npos ? target : target.substr(0, fragment);
      if (file.empty()) continue;
      const fs::path resolved = (path.parent_path() / file).lexically_normal();
      const std::string relative = resolved.lexically_relative(kSourceDir).string();
      const bool escapes_repo = relative.rfind("..", 0) == 0;
      if (escapes_repo || !fs::exists(resolved)) {
        broken.push_back(path.lexically_relative(kSourceDir).string() + " -> " + target);
      }
    }
  }

  INFO("broken links: " << [&] {
    std::string joined;
    for (const std::string& link : broken) joined += link + "; ";
    return joined;
  }());
  CHECK(broken.empty());
}

TEST_CASE("every web page script is present and its cross-module symbols are defined",
          "[rules][web]") {
  const fs::path web = kSourceDir / "web";
  const std::string html = ReadFile(web / "index.html");
  const std::vector<std::string> scripts = LocalPageScripts(html);
  REQUIRE_FALSE(scripts.empty());
  CHECK(scripts.front() == "input/approval.js");
  CHECK(scripts.back() == "app.js");

  std::vector<std::string> missing;
  for (const std::string& src : scripts) {
    if (!fs::is_regular_file(web / src)) missing.push_back(src);
  }
  INFO("missing scripts: " << [&] {
    std::string joined;
    for (const std::string& src : missing) joined += src + " ";
    return joined;
  }());
  CHECK(missing.empty());

  std::vector<fs::path> on_disk;
  for (const auto& entry : fs::recursive_directory_iterator(web)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".js") continue;
    const std::string relative = entry.path().lexically_relative(web).generic_string();
    if (std::find(scripts.begin(), scripts.end(), relative) == scripts.end()) {
      on_disk.push_back(entry.path());
    }
  }
  INFO("scripts not loaded by index.html: " << [&] {
    std::string joined;
    for (const fs::path& path : on_disk) joined += path.lexically_relative(web).string() + " ";
    return joined;
  }());
  CHECK(on_disk.empty());

  std::vector<std::string> prefixes;
  std::string cumulative;
  for (const std::string& src : scripts) {
    cumulative += ReadFile(web / src) + '\n';
    prefixes.push_back(cumulative);
  }

  std::string undefined;
  for (const auto& [name, symbols] : std::vector<std::pair<std::string, std::vector<std::string>>>{
           {"shell/session.js",
            {"groupHistory", "createMessage", "createSystemMessage", "newBlockId",
             "showNotice", "showUsage", "renderAgentStatus", "renderToolList",
             "setModelBindingLabel",  "setSessionContextWindow", "fetchJson", "postJson"}},
           {"app.js",
            {"installAttachInput", "connectWebSocket", "loadTranscription", "loadWebSearch",
             "loadEndpoints", "loadSession", "toggleRecording", "sendMessage", "cancelEdit",
             "resizeComposerInput", "productDefaultProtocol", "renderProtocolChoices",
             "routeAddress", "renderReasoningChoices", "loadModelsFor"}},
       }) {
    const auto it = std::find(scripts.begin(), scripts.end(), name);
    if (it == scripts.end()) {
      undefined += name + "(script) ";
      continue;
    }
    const std::string& available = prefixes[static_cast<std::size_t>(it - scripts.begin())];
    for (const std::string& symbol : symbols) {
      if (!DefinesSymbol(available, symbol)) undefined += name + ":" + symbol + " ";
    }
  }

  static const std::vector<std::string> kBoundaries{
      "groupHistory",          "blockFromHistory",      "coerceBlock",
      "newBlockId",            "findBlock",             "applyBlockFrame",
      "createMessage",         "createSystemMessage",   "renderBlocks",
      "showNotice",            "hideNotice",            "setConnectionState",
      "sendFrame",             "connectWebSocket",      "showUsage",
      "renderAgentStatus",     "setModelBindingLabel",  "setSessionContextWindow",
      "renderToolList",        "loadHistory",           "loadSession",
      "loadEndpoints",         "fetchJson",             "postJson",
      "postBytes",             "sendMessage",           "sendText",
      "beginEdit",             "cancelEdit",            "setComposerMode",
      "sendEdit",              "installAttachInput",    "clearAttachments",
      "attachmentIds",         "refreshAttachCapabilities", "renderMicButton",
      "fillModelChoices",      "modelError",            "renderReasoningChoices",
      "wireReasoningChoices",  "withBusy",              "configPageEvents",
      "showApprovalBar",       "startAssistantMessage", "finishAssistantMessage",
      "removeCurrentAssistantMessage", "syncKeyedChildren", "renderMarkdown",
      "renderAttachments",     "ReasoningBlock",        "TextBlock",
      "ToolBlock",             "BLOCK_TYPES",           "PU",
  };
  for (const std::string& symbol : kBoundaries) {
    if (!DefinesSymbol(cumulative, symbol)) undefined += symbol + " ";
  }
  INFO("undefined or out-of-order page symbols: " << undefined);
  CHECK(undefined.empty());
}
