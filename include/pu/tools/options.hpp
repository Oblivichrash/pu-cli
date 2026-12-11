// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/program_options.hpp>

#include <string>
#include <vector>

namespace pu::tools {

// How many times a flag may appear on one command line: never with a value, once with one,
// or once per value.
enum class Arity {
  kNone,
  kOne,
  kMany,
};

// One flag: its name, what it does, and how many values it takes.
struct OptionSpec {
  const char* name;
  const char* help;
  Arity arity;
};

// Declares one flag into a description. The cardinality is the spec's own fact, so a flag
// means the same thing wherever it is declared.
inline void Declare(boost::program_options::options_description& into, const OptionSpec& option) {
  switch (option.arity) {
    case Arity::kMany:
      into.add_options()(option.name, boost::program_options::value<std::vector<std::string>>(),
                         option.help);
      return;
    case Arity::kOne:
      into.add_options()(option.name, boost::program_options::value<std::string>(), option.help);
      return;
    case Arity::kNone:
      into.add_options()(option.name, option.help);
      return;
  }
}

}  // namespace pu::tools
