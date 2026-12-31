// SPDX-License-Identifier: GPL-3.0-only

#include "serve/serve_api_routes.hpp"

#include "pu/core/json.hpp"
#include "pu/session/session.hpp"
#include "serve/error.hpp"

#include <system_error>

// The settings resource group. It is the only `/api/*` group that answers from
// a view of its own rather than from the session, and the only one that edits
// what every other group reads back, so it keeps its own translation unit.
namespace pu::serve::detail {

// Shared with serve_api_routes.cpp: /api/session reports the same view.
boost::json::array SettingsArray(Runtime& runtime) {
  boost::json::array settings;
  for (const session::SettingView& view : runtime.Settings()) {
    settings.push_back(boost::json::object{
        {"name", view.name},
        {"type", view.type},
        {"value", view.value},
        {"source", view.source},
        {"agent_value", view.agent_value},
    });
  }
  return settings;
}

namespace {

boost::json::value SettingsBody(Runtime& runtime) {
  return boost::json::object{{"settings", SettingsArray(runtime)}};
}

}  // namespace

boost::json::value HandleApiSettings(Call& call, const boost::json::value&) {
  return SettingsBody(call.runtime);
}

boost::json::value HandleApiSetSetting(Call& call, const boost::json::value& body) {
  RequireString(body, "name");
  const std::string name = boost::json::value_to<std::string>(body.at("name"));
  const boost::json::value raw =
      json::HasKey(body, "value") ? body.at("value") : boost::json::value();
  call.runtime.SetSetting(name, raw);
  return SettingsBody(call.runtime);
}

boost::json::value HandleApiResetSettings(Call& call, const boost::json::value&) {
  call.runtime.ClearSettings();
  return SettingsBody(call.runtime);
}

}  // namespace pu::serve::detail
