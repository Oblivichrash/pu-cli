// SPDX-License-Identifier: GPL-3.0-only


#include <catch2/catch_test_macros.hpp>

#include <sstream>
#include <string>

#include "pu/runtime/answer.hpp"

namespace {

using pu::ExecutionResult;

ExecutionResult MakeResult(std::string content, bool streamed) {
  ExecutionResult result;
  result.content = std::move(content);
  result.was_streamed = streamed;
  return result;
}

}  // namespace

TEST_CASE("An answer ends on its own line", "[answer]") {
  {
    std::ostringstream out;
    pu::runtime::PrintAnswer(MakeResult("hello", false), out);
    REQUIRE(out.str() == "hello\n");
  }

  {
    std::ostringstream out;
    pu::runtime::PrintAnswer(MakeResult("hello", true), out);
    REQUIRE(out.str() == "\n");
  }

  {
    std::ostringstream out;
    pu::runtime::PrintAnswer(MakeResult("", false), out);
    REQUIRE(out.str() == "\n");
  }
}

TEST_CASE("A command's own output is printed once and unspaced", "[answer]") {
  ExecutionResult result = MakeResult("commands:\n  ask  ...", false);
  result.was_command = true;

  std::ostringstream out;
  pu::runtime::PrintAnswer(result, out);
  REQUIRE(out.str() == "commands:\n  ask  ...\n");

  std::ostringstream empty_out;
  result.content.clear();
  pu::runtime::PrintAnswer(result, empty_out);
  REQUIRE(empty_out.str().empty());
}

TEST_CASE("A failed turn prints nothing on the answer stream", "[answer]") {
  ExecutionResult result = MakeResult("half a repl", true);
  result.has_error = true;
  result.error_message = "provider refused";

  std::ostringstream out;
  pu::runtime::PrintAnswer(result, out);
  REQUIRE(out.str().empty());

  std::ostringstream err;
  pu::runtime::PrintFailure(result, err);
  REQUIRE(err.str() == "provider refused\n");
}

TEST_CASE("A turn that did not fail says nothing on the error stream", "[answer]") {
  ExecutionResult result = MakeResult("hello", false);
  result.error_message = "a message nobody should print";

  std::ostringstream err;
  pu::runtime::PrintFailure(result, err);
  REQUIRE(err.str().empty());
}
