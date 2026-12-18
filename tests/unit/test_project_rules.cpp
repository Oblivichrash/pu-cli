// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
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

std::vector<std::string> ScriptSources(const std::string& html) {
  static const std::regex kScript{R"X(<script[^>]*\ssrc="([^"]+)")X"};
  std::vector<std::string> sources;
  for (std::sregex_iterator it(html.begin(), html.end(), kScript), end; it != end; ++it) {
    sources.push_back((*it)[1].str());
  }
  return sources;
}

}  // namespace

TEST_CASE("the page loads every module it ships and ships every module it loads",
          "[rules][page]") {
  const fs::path web = kSourceDir / "web";
  const std::vector<std::string> declared = ScriptSources(ReadFile(web / "index.html"));

  std::set<std::string> loaded;
  for (const std::string& source : declared) {
    if (source.find("://") != std::string::npos) continue;
    loaded.insert(source);
  }

  std::vector<std::string> shipped;
  for (const auto& entry : fs::recursive_directory_iterator(web)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".js") continue;
    shipped.push_back(entry.path().lexically_relative(web).generic_string());
  }

  std::vector<std::string> missing_tag;
  std::vector<std::string> missing_file;
  for (const std::string& name : shipped) {
    if (loaded.count(name) == 0) missing_tag.push_back(name);
  }
  for (const std::string& name : loaded) {
    if (!fs::exists(web / name)) missing_file.push_back(name);
  }

  INFO("shipped but not loaded: " << [&] {
    std::string joined;
    for (const std::string& name : missing_tag) joined += name + " ";
    return joined;
  }());
  INFO("loaded but not shipped: " << [&] {
    std::string joined;
    for (const std::string& name : missing_file) joined += name + " ";
    return joined;
  }());
  CHECK(missing_tag.empty());
  CHECK(missing_file.empty());

  fs::path app;
  for (const std::string& name : declared) {
    if (name == "app.js") app = web / name;
  }
  REQUIRE(fs::exists(app));
  const std::size_t position = [&] {
    const std::vector<std::string> order = declared;
    return static_cast<std::size_t>(
        std::find(order.rbegin(), order.rend(), std::string("app.js")) - order.rbegin());
  }();
  CHECK(position == 0);
}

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


TEST_CASE("product facts do not leak into shared protocol code", "[rules][products]") {
  const std::regex kProductBranch{R"(ProductId::k[A-Z]\w+)"};
  const std::regex kProductAddress{
      R"(https?://(api\.openai|api\.anthropic|api\.deepseek|integrate\.api\.nvidia|www\.workbuddy|localhost:11434|localhost:8080))"};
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
