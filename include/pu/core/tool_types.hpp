// SPDX-License-Identifier: GPL-3.0-only
#pragma once


#include <string>

#include <boost/json.hpp>

namespace pu {

struct ToolDefinition {
  std::string name;
  std::string description;
  boost::json::value parameters;

  const boost::json::value& Parameters() const {
    static const boost::json::value kEmpty = boost::json::object{};
    return parameters.is_object() ? parameters : kEmpty;
  }
};

struct ToolCall {
  std::string id;
  std::string name;
  boost::json::value arguments;
};

}  // namespace pu
