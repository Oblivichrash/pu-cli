// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>

#include <boost/json.hpp>

#include "serve/serve_internal.hpp"

// The `/api/*` route handlers. Each resource group answers from the runtime's
// own views instead of reaching into the session, so the dispatch table in
// serve_http_routes.cpp stays a table and nothing more.
namespace pu::serve::detail {

std::string WorkspaceLabel(const std::string& directory);
void RequireString(const boost::json::value& body, std::string_view key);

// Defined in serve_settings_routes.cpp; /api/session reports the same view.
boost::json::array SettingsArray(Runtime& runtime);

boost::json::value HandleApiSession(Call& call, const boost::json::value&);
boost::json::value HandleApiHistory(Call& call, const boost::json::value&);
boost::json::value HandleApiModelBinding(Call& call, const boost::json::value&);
boost::json::value HandleApiSetModelBinding(Call& call, const boost::json::value& body);
boost::json::value HandleApiTranscription(Call& call, const boost::json::value&);
boost::json::value HandleApiSetTranscription(Call& call, const boost::json::value& body);
boost::json::value HandleApiWebSearch(Call& call, const boost::json::value&);
boost::json::value HandleApiSetWebSearch(Call& call, const boost::json::value& body);
boost::json::value HandleApiProducts(Call& call, const boost::json::value&);
boost::json::value HandleApiCapabilities(Call& call, const boost::json::value&);
boost::json::value HandleApiCatalogue(Call& call, const boost::json::value&);
boost::json::value HandleApiRewind(Call& call, const boost::json::value& body);
boost::json::value HandleApiSettings(Call& call, const boost::json::value&);
boost::json::value HandleApiSetSetting(Call& call, const boost::json::value& body);
boost::json::value HandleApiResetSettings(Call& call, const boost::json::value&);

}  // namespace pu::serve::detail
