// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <boost/program_options.hpp>

#include <string>
#include <vector>

namespace pu::tools {

// One flag: its name, what it does, and whether it takes a value.
struct OptionSpec {
  const char* name;
  const char* help;
  bool takes_value;
};

// Declares one flag into a description. The repeatable ones are named here
// rather than at each use, so a flag means the same thing wherever it is
// declared.
inline void Declare(boost::program_options::options_description& into, const OptionSpec& option) {
  const std::string name(option.name);
  if (name == "header" || name == "image" || name == "file") {
    into.add_options()(option.name, boost::program_options::value<std::vector<std::string>>(),
                       option.help);
    return;
  }
  if (option.takes_value) {
    into.add_options()(option.name, boost::program_options::value<std::string>(), option.help);
  } else {
    into.add_options()(option.name, option.help);
  }
}

}  // namespace pu::tools
