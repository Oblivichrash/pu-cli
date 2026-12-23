// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/cancellation.hpp"
#include <cstddef>
#include <string>
#include <string_view>



namespace pu::core {

enum class Keep { kHead, kEnd };

struct Extent {
  std::size_t lines = 0;     // what the command printed
  std::size_t bytes = 0;     // what the command printed
  std::size_t retained = 0;  // what the buffer kept
  bool from_end = false;

  bool truncated() const { return retained < lines; }
  std::size_t skipped() const { return from_end && lines > retained ? lines - retained : 0; }
};

struct Verdict {
  std::string command;
  bool ok = false;
  int exit_code = 0;
  std::string error;

  bool stopped = false;
};

inline constexpr const char* kCommandStoppedReceipt =
    "The user stopped this command while it was running. The turn is still going, so the rest of "
    "your plan is unaffected. Do not repeat this command unchanged; either adjust it or continue "
    "with something else";

struct Captured {
  std::string text;
  Extent extent;
};

struct Ran {
  Verdict verdict;
  Captured captured;
};

Ran Run(std::string_view command, const CancellationToken& stop, std::string_view working_dir,
        std::size_t max_bytes, Keep keep = Keep::kHead);

}  // namespace pu::core
