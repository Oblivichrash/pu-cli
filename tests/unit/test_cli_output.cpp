// SPDX-License-Identifier: GPL-3.0-only
#include <catch2/catch_test_macros.hpp>

#include "cli/cli_output.hpp"

#include <iostream>
#include <sstream>
#include <string>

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

TEST_CASE("The CLI keeps the answer on stdout and tool progress on stderr", "[cli][output]") {
  CapturedStream out(std::cout);
  CapturedStream err(std::cerr);
  pu::cli::detail::CliOutput output;

  output(pu::TextOutputEvent("answer", true));
  pu::ToolCall call;
  call.id = "call_1";
  call.name = "bash";
  call.arguments = boost::json::object{{"command", "secret command"}};
  output(pu::ToolStartOutputEvent(call));
  output(pu::ToolEndOutputEvent("call_1", "bash", call.arguments, "secret output", "",
                                 boost::json::object{}, boost::json::object{}, 12));

  CHECK(out.text() == "answer");
  CHECK(err.text().find("tool: bash...") != std::string::npos);
  CHECK(err.text().find("tool: bash done (12 ms)") != std::string::npos);
  CHECK(err.text().find("secret command") == std::string::npos);
  CHECK(err.text().find("secret output") == std::string::npos);
}

TEST_CASE("The CLI closes a reasoning block before its next output", "[cli][output]") {
  CapturedStream err(std::cerr);
  pu::cli::detail::CliOutput output;

  output(pu::ReasoningOutputEvent("why", true));
  output.Finish();

  CHECK(err.text().find("reasoning:") != std::string::npos);
  CHECK(err.text().back() == '\n');
}
