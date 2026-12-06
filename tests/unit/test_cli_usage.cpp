// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <iostream>
#include <sstream>
#include <string>

#include "pu/app/cli.hpp"
#include "pu/core/platform.hpp"
#include "pu/runtime/runtime.hpp"
#include "tests/mocks/serve_harness.hpp"

namespace {

class CapturedStream {
 public:
  explicit CapturedStream(std::ostream& stream)
      : stream_(stream), old_(stream.rdbuf(buffer_.rdbuf())) {}
  ~CapturedStream() { stream_.rdbuf(old_); }
  std::string text() const { return buffer_.str(); }

 private:
  std::ostream& stream_;
  std::ostringstream buffer_;
  std::streambuf* old_;
};

}  // namespace

TEST_CASE("The usage flag writes the cost to stderr and leaves stdout to the answer",
          "[cli][usage]") {
  pu::tests::ServeHarness harness;

  CapturedStream out(std::cout);
  CapturedStream err(std::cerr);
  const int status =
      pu::cli::RunAsk("hello", harness.RuntimeRef(), /*show_usage=*/true);

  REQUIRE(status == static_cast<int>(pu::cli::ExitCode::kOk));
  REQUIRE(err.text().find("usage:") != std::string::npos);
  REQUIRE(err.text().find("prompt") != std::string::npos);
  REQUIRE(err.text().find("completion") != std::string::npos);
  REQUIRE(out.text().find("usage:") == std::string::npos);
}

TEST_CASE("Without the flag the cost is not printed at all", "[cli][usage]") {
  pu::tests::ServeHarness harness;

  CapturedStream err(std::cerr);
  const int status =
      pu::cli::RunAsk("hello", harness.RuntimeRef(), /*show_usage=*/false);

  REQUIRE(status == static_cast<int>(pu::cli::ExitCode::kOk));
  REQUIRE(err.text().find("usage:") == std::string::npos);
}
