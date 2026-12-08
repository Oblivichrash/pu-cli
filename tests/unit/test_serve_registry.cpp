// SPDX-License-Identifier: GPL-3.0-only

#include "pu/serve/serve_registry.hpp"
#include "pu/core/platform.hpp"
#include "tests/mocks/test_helpers.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <string>

using namespace pu;
using namespace pu::tests;

namespace fs = std::filesystem;

namespace {

fs::path ScopedHome() {
  static const fs::path home = [] {
    const fs::path path = UniqueTempPath("pu_test_home");
    fs::create_directories(path);
    return path;
  }();
  return home;
}

serve::ServeRecord Record(int pid, std::uint16_t port, const std::string& directory) {
  return serve::ServeRecord{directory, "127.0.0.1", port, pid,
                             platform::ProcessStartToken(pid)};
}

struct HomeScope {
  HomeScope() : home(ScopedHome()), env("HOME", home.string()) {}
  ~HomeScope() {
    std::error_code ec;
    fs::remove(home / ".pu" / "serve.json", ec);
    fs::remove_all(home, ec);
  }
  fs::path home;
  ScopedEnvVar env;
};

}  // namespace

TEST_CASE("a server registered from one directory is readable from another") {
  HomeScope scoped;
  const int pid = platform::CurrentProcessId();

  REQUIRE(serve::ServeRegistryPath() == (scoped.home / ".pu" / "serve.json").string());
  REQUIRE_FALSE(serve::RegisterServeRecord(Record(pid, 8811, "/work/one")).empty());

  const auto records = serve::LiveServeRecords();
  REQUIRE(records.size() == 1);
  CHECK(records.front().directory == "/work/one");
  CHECK(records.front().bind == "127.0.0.1");
  CHECK(records.front().pid == pid);
  CHECK(records.front().started == platform::ProcessStartToken(pid));

  serve::UnregisterServeRecord(pid);
  CHECK(serve::LiveServeRecords().empty());
}

TEST_CASE("a server whose process has stopped is dropped from the list") {
  HomeScope scoped;
  const int here = platform::CurrentProcessId();
  const std::string path = serve::ServeRegistryPath();

  REQUIRE_FALSE(serve::RegisterServeRecord(Record(here, 8812, "/work/here")).empty());
  REQUIRE_FALSE(serve::RegisterServeRecord(Record(-1, 8813, "/work/gone")).empty());
  REQUIRE(fs::exists(path));

  const auto records = serve::LiveServeRecords();
  REQUIRE(records.size() == 1);
  CHECK(records.front().port == 8812);
  CHECK(fs::file_size(path) < 200);

  serve::UnregisterServeRecord(here);
}

TEST_CASE("registering again replaces what this process said before") {
  HomeScope scoped;
  const int pid = platform::CurrentProcessId();

  REQUIRE_FALSE(serve::RegisterServeRecord(Record(pid, 8814, "/work/before")).empty());
  REQUIRE_FALSE(serve::RegisterServeRecord(Record(pid, 8815, "/work/after")).empty());

  const auto records = serve::LiveServeRecords();
  REQUIRE(records.size() == 1);
  CHECK(records.front().port == 8815);
  CHECK(records.front().directory == "/work/after");

  serve::UnregisterServeRecord(pid);
}

TEST_CASE("a workspace is named by its last two segments") {
  CHECK(serve::WorkspaceLabel("/home/a/pu-cli") == "a/pu-cli");
  CHECK(serve::WorkspaceLabel("/home/a/pu-cli/") == "a/pu-cli");
  CHECK(serve::WorkspaceLabel("pu-cli") == "pu-cli");
  CHECK(serve::WorkspaceLabel("/srv/work/one/two/three") == "two/three");
  CHECK(serve::WorkspaceLabel("") == "");

  CHECK(serve::WorkspaceLabel("/home/a/pu-cli/.") == "a/pu-cli");
  CHECK(serve::WorkspaceLabel("/home/a/pu-cli/../other") == "a/other");
  CHECK(serve::WorkspaceLabel("/home/a/work/./pu-cli") == "work/pu-cli");
}

TEST_CASE("the list of other servers leaves this process's own record out") {
  const std::vector<serve::ServeRecord> all{
      {"/work/one", "127.0.0.1", 8811, 100},
      {"/work/two", "127.0.0.1", 8812, 200},
      {"/work/three", "0.0.0.0", 8813, 300},
  };

  const auto others = serve::OthersAmong(all, 200);
  REQUIRE(others.size() == 2);
  CHECK(others[0].directory == "/work/one");
  CHECK(others[1].directory == "/work/three");

  CHECK(serve::OthersAmong(all, 999).size() == 3);
  CHECK(serve::OthersAmong({}, 100).empty());
}

TEST_CASE("a record whose pid now belongs to another program is not a running server") {
  HomeScope scoped;
  const int pid = platform::CurrentProcessId();
  const std::string real = platform::ProcessStartToken(pid);

  serve::ServeRecord record = Record(pid, 8816, "/work/one");
  REQUIRE(record.started == real);

  if (!real.empty()) {
    serve::ServeRecord stale = record;
    stale.started = real + "0";
    CHECK_FALSE(serve::StillRunning(stale));

    serve::ServeRecord unstamped = record;
    unstamped.started.clear();
    CHECK(serve::StillRunning(unstamped));
  }

  CHECK(serve::StillRunning(record));

  serve::ServeRecord gone = Record(-1, 8817, "/work/gone");
  CHECK_FALSE(serve::StillRunning(gone));
}

TEST_CASE("a process is running when this one is") {
  CHECK(platform::ProcessRunning(platform::CurrentProcessId()));
  CHECK_FALSE(platform::ProcessRunning(-1));
}
