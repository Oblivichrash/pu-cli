// SPDX-License-Identifier: GPL-3.0-only
#include "pu/session/error.hpp"
#include "pu/core/error.hpp"
#include "serve/error.hpp"
#include <system_error>
#include "serve/serve_internal.hpp"
#include "serve/serve_api_routes.hpp"
#include "output_frames.hpp"

#include <boost/beast.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <condition_variable>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "pu/config/agents.hpp"
#include "pu/core/platform.hpp"
#include "pu/session/message.hpp"

#include "pu/core/json.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/speech.hpp"
#include "pu/llm/transcribe.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/session/session.hpp"
#include "pu/core/tool_result.hpp"

namespace pu::serve::detail {
namespace {

namespace beast = boost::beast;
namespace http = beast::http;

void SendJson(http::response<http::string_body>& res, unsigned status,
              const boost::json::value& jv) {
  res.result(status);
  res.set(http::field::content_type, "application/json");
  res.body() = boost::json::serialize(jv);
  res.prepare_payload();
}

void SendError(http::response<http::string_body>& res, unsigned status, std::string_view message) {
  SendJson(res, status, boost::json::object{{"success", false}, {"error", std::string(message)}});
}

unsigned ErrorStatus(const std::system_error& e) {
  return status_for(e.code());
}

std::vector<std::string> Segments(const std::string& directory) {
  std::vector<std::string> parts;
  for (const auto& part : std::filesystem::path(directory).lexically_normal()) {
    const std::string text = part.string();
    if (text.empty() || text == "/" || text == "." || text == "..") continue;
    parts.push_back(text);
  }
  return parts;
}

}  // namespace

// Shared with serve_api_routes.cpp, which formats the same labels.
std::string WorkspaceLabel(const std::string& directory) {
  const std::vector<std::string> parts = Segments(directory);
  if (parts.empty()) return directory;
  if (parts.size() == 1) return parts.front();
  return parts[parts.size() - 2] + "/" + parts.back();
}

namespace {

void SendRefusal(http::response<http::string_body>& res, Admission admission,
                 std::string_view target) {
  switch (admission) {
    case Admission::kAllowed:
      return;
    case Admission::kNotFromHere:
      SendError(res, 403, std::string(target) + " is answered on the machine the server runs on");
      return;
  }
}

boost::json::value ParseBody(const http::request<http::string_body>& req) {
  if (req.body().empty()) return boost::json::object{};
  return boost::json::parse(req.body());
}

}  // namespace

void RequireString(const boost::json::value& body, std::string_view key) {
  if (!json::HasKey(body, key) || !body.at(key).is_string()) {
    throw std::system_error{errc::invalid_body, "Missing or invalid '" + std::string(key) + "'"};
  }
}

namespace {

bool IsPageFile(std::string_view target) {
  if (target == "/") return true;
  const std::filesystem::path relative{std::string(target.substr(1))};
  if (relative.empty() || relative.has_root_path()) return false;
  const std::filesystem::path base = std::filesystem::path(GetWebDir());
  // Walk the segments so a ".." anywhere escapes the page directory, while a
  // plain subdirectory like lib/ still serves.
  std::filesystem::path resolved = base;
  for (const std::filesystem::path& part : relative) {
    if (part == "..") return false;
    resolved /= part;
  }
  std::error_code ec;
  return std::filesystem::is_regular_file(resolved, ec);
}

}  // namespace

const std::string& GetWebDir();

std::filesystem::path ExecutableDir() {
#if defined(_WIN32)
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                            static_cast<DWORD>(buffer.size()));
    if (length == 0) return {};
    if (length < buffer.size()) {
      return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
    }
    buffer.resize(buffer.size() * 2);
  }
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::vector<char> buffer(size);
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
  std::error_code ec;
  auto resolved = std::filesystem::weakly_canonical(buffer.data(), ec);
  return ec ? std::filesystem::path(buffer.data()).parent_path() : resolved.parent_path();
#else
  std::error_code ec;
  auto resolved = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? std::filesystem::path{} : resolved.parent_path();
#endif
}

std::string QueryValue(const std::string& query, std::string_view name) {
  std::size_t at = 0;
  while (at < query.size()) {
    const std::size_t end = query.find('&', at);
    const std::string_view pair(query.data() + at,
                               (end == std::string::npos ? query.size() : end) - at);
    const std::size_t eq = pair.find('=');
    if (eq != std::string_view::npos && pair.substr(0, eq) == name) {
      return std::string(pair.substr(eq + 1));
    }
    if (end == std::string::npos) break;
    at = end + 1;
  }
  return {};
}

// Resolved once, then reused: the page directory does not change while the
// process runs, and every request asks for it again.
std::string g_web_dir;
std::mutex g_web_dir_mutex;

const std::string& GetWebDir() {
  std::lock_guard<std::mutex> lock(g_web_dir_mutex);
  std::string& dir = g_web_dir;
  {
    const char* env = std::getenv("PU_WEB_DIR");
    if (env && *env) {
      dir = env;
      return dir;
    }
    // A page beside the executable or under the install prefix wins; a
    // workspace elsewhere must not hide it, but still serves as the fallback.
    std::vector<std::filesystem::path> candidates;
    if (const std::filesystem::path exe_dir = ExecutableDir(); !exe_dir.empty()) {
      candidates.push_back(exe_dir / "web");
      candidates.push_back(exe_dir / ".." / "share" / "pu" / "web");
    }
    for (const auto& d : candidates) {
      if (std::filesystem::exists(d) && std::filesystem::is_directory(d)) {
        dir = d.string();
        return dir;
      }
    }
    dir = "./web";
  }
  return dir;
}

namespace {

void ServeAttachment(Runtime& runtime, const std::string& id,
                     http::response<http::string_body>& res) {
  const auto buffer = id.empty() ? std::nullopt : runtime.FindPayload(id);
  if (!buffer) {
    res.result(http::status::not_found);
    res.prepare_payload();
    return;
  }
  res.result(http::status::ok);
  res.body() = buffer->bytes;
  res.set(http::field::content_type, buffer->media_type.empty() ? "application/octet-stream"
                                                                : buffer->media_type);
  res.set(http::field::cache_control, "private, max-age=31536000, immutable");
  res.prepare_payload();
}

std::string PercentDecode(std::string_view text) {
  std::string decoded;
  decoded.reserve(text.size());
  for (std::size_t at = 0; at < text.size(); ++at) {
    if (text[at] == '%' && at + 2 < text.size()) {
      const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
      };
      const int high = hex(text[at + 1]);
      const int low = hex(text[at + 2]);
      if (high >= 0 && low >= 0) {
        decoded.push_back(static_cast<char>(high * 16 + low));
        at += 2;
        continue;
      }
    }
    decoded.push_back(text[at]);
  }
  return decoded;
}

void StoreAttachment(Runtime& runtime, const http::request<http::string_body>& req,
                     http::response<http::string_body>& res) {
  std::string type = req[http::field::content_type].empty()
                         ? std::string{}
                         : std::string(req[http::field::content_type]);
  if (const std::size_t semi = type.find(';'); semi != std::string::npos) {
    type.resize(semi);
  }
  if (type.empty()) type = "application/octet-stream";
  const std::string name = [&] {
    const auto& field = req[http::field::content_disposition];
    if (field.empty()) return std::string{};
    const std::string_view text(field.data(), field.size());
    const std::size_t at = text.find("filename=");
    if (at == std::string_view::npos) return std::string{};
    std::string_view value = text.substr(at + 9);
    if (!value.empty() && value.front() == '"') value = value.substr(1, value.rfind('"') - 1);
    return PercentDecode(value);
  }();

  const std::string id = runtime.AttachPayload(std::string(req.body()), type, name);
  if (id.empty()) {
    res.result(http::status::payload_too_large);
    res.body() = boost::json::serialize(boost::json::object{{
        "error", "That file is larger than this workspace's bound for " + type + " (" +
                     std::to_string(runtime.PayloadBound(type)) + " bytes)",
    }});
    res.set(http::field::content_type, "application/json");
    res.prepare_payload();
    return;
  }
  res.result(http::status::ok);
  res.body() = boost::json::serialize(
      boost::json::value{{"id", id}, {"media_type", type}, {"name", name}});
  res.set(http::field::content_type, "application/json");
  res.prepare_payload();
}

void TranscribeAudio(Runtime& runtime, const http::request<http::string_body>& req,
                     http::response<http::string_body>& res) {
  std::string type = req[http::field::content_type].empty()
                         ? std::string{}
                         : std::string(req[http::field::content_type]);
  if (const std::size_t semi = type.find(';'); semi != std::string::npos) type.resize(semi);
  if (!type.starts_with("audio/")) {
    res.result(http::status::unsupported_media_type);
    res.body() = R"({"error":"Transcription takes recorded audio"})";
    res.set(http::field::content_type, "application/json");
    res.prepare_payload();
    return;
  }
  if (req.body().empty()) throw std::system_error{errc::invalid_body, "No audio arrived"};

  if (req.body().size() > runtime.PayloadBound(type)) {
    res.result(http::status::payload_too_large);
    res.body() = boost::json::serialize(boost::json::object{{
        "error", "That recording is larger than this workspace's bound for " + type + " (" +
                     std::to_string(runtime.PayloadBound(type)) + " bytes)",
    }});
    res.set(http::field::content_type, "application/json");
    res.prepare_payload();
    return;
  }

  const std::string target = std::string(req.target());
  const std::size_t question = target.find('?');
  const std::string language =
      question == std::string::npos
          ? std::string{}
          : QueryValue(target.substr(question + 1), "language");

  std::string transcript;
  try {
    transcript = llm::Transcribe(runtime.CurrentModelBinding(), runtime.CurrentTranscription(),
                                 runtime.Http(), std::string(req.body()), type, language);
  } catch (const std::system_error& e) {
    SendError(res, ErrorStatus(e), e.what());
    return;
  }

  SendJson(res, 200, boost::json::object{{"text", transcript}});
}

void ServeFile(const std::string& target, http::response<http::string_body>& res) {
  const std::filesystem::path base = GetWebDir();
  const std::filesystem::path path = base / (target == "/" ? "index.html" : target.substr(1));

  std::ifstream file(path, std::ios::binary);
  if (!file.is_open()) {
    res.result(http::status::not_found);
    res.prepare_payload();
    return;
  }
  std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  res.result(http::status::ok);
  res.body() = std::move(content);
  res.set(http::field::cache_control, "no-cache");
  const std::string extension = path.extension().string();
  if (extension == ".html")
    res.set(http::field::content_type, "text/html");
  else if (extension == ".css")
    res.set(http::field::content_type, "text/css");
  else if (extension == ".js")
    res.set(http::field::content_type, "application/javascript");
  else
    res.set(http::field::content_type, "application/octet-stream");
  res.prepare_payload();
}


constexpr Route kRoutes[] = {
    {"/api/session", http::verb::get, &HandleApiSession, "", Audience::kAnyone, 200, false},
    {"/api/history", http::verb::get, &HandleApiHistory, "messages", Audience::kAnyone, 200, false},
    {"/api/model-binding", http::verb::get, &HandleApiModelBinding, "model_binding", Audience::kAnyone, 200, false},
    {"/api/model-binding", http::verb::post, &HandleApiSetModelBinding, "model_binding", Audience::kAnyone, 200, true},
    {"/api/model-binding", http::verb::get, &HandleApiModelBinding, "", Audience::kAnyone, 200, false},
    {"/api/model-binding", http::verb::post, &HandleApiSetModelBinding, "", Audience::kAnyone, 200, true},
    {"/api/transcription", http::verb::get, &HandleApiTranscription, "transcription", Audience::kAnyone, 200, false},
    {"/api/transcription", http::verb::post, &HandleApiSetTranscription, "transcription", Audience::kAnyone, 200, true},
    {"/api/web-search", http::verb::get, &HandleApiWebSearch, "web_search", Audience::kAnyone, 200, false},
    {"/api/web-search", http::verb::post, &HandleApiSetWebSearch, "web_search", Audience::kAnyone, 200, true},
    {"/api/products", http::verb::get, &HandleApiProducts, "", Audience::kAnyone, 200, false},
    {"/api/capabilities", http::verb::get, &HandleApiCapabilities, "", Audience::kAnyone, 200, false},
    {"/api/catalogue", http::verb::get, &HandleApiCatalogue, "", Audience::kAnyone, 200, false},
    {"/api/rewind", http::verb::post, &HandleApiRewind, "", Audience::kAnyone, 200, true},
    {"/api/settings", http::verb::get, &HandleApiSettings, "", Audience::kAnyone, 200, false},
    {"/api/settings", http::verb::post, &HandleApiSetSetting, "", Audience::kAnyone, 200, true},
    {"/api/settings/reset", http::verb::post, &HandleApiResetSettings, "", Audience::kAnyone, 200, false},
};

boost::json::value Wrap(std::string_view key, boost::json::value result) {
  if (!key.empty()) {
    return boost::json::object{{std::string(key), std::move(result)}, {"success", true}};
  }
  boost::json::object body = result.is_object() ? std::move(result.as_object())
                                                : boost::json::object{};
  body["success"] = true;
  return body;
}

}  // namespace

bool IsLoopback(const std::string& address) {
  return address.rfind("127.", 0) == 0 || address == "::1" || address == "::ffff:127.0.0.1";
}

Admission Admit(Audience audience, const std::string& address) {
  switch (audience) {
    case Audience::kAnyone:
      return Admission::kAllowed;
    case Audience::kLoopback:
      return IsLoopback(address) ? Admission::kAllowed : Admission::kNotFromHere;
  }
  return Admission::kAllowed;
}

std::span<const Route> HttpRoutes() { return kRoutes; }

std::string PeerAddress(tcp::socket& socket, beast::error_code& ec) {
  const tcp::endpoint endpoint = socket.remote_endpoint(ec);
  return ec ? std::string{} : endpoint.address().to_string();
}

void DispatchHttpRequest(Runtime& runtime, std::mutex& io_mutex,
                         http::request<http::string_body>&& req,
                         http::response<http::string_body>& res, const std::string& peer,
                         std::uint16_t port) {
  const std::string_view request_target = req.target();
  const std::size_t question = request_target.find('?');
  const std::string_view target = request_target.substr(0, question);
  const std::string_view query =
      question == std::string_view::npos ? std::string_view{} : request_target.substr(question + 1);

  if (IsPageFile(target)) {
    ServeFile(std::string(target), res);
    return;
  }

  if (target == "/api/attachment") {
    const Admission admission = Admit(Audience::kAnyone, peer);
    if (admission != Admission::kAllowed) {
      SendRefusal(res, admission, target);
      return;
    }
    std::lock_guard<std::mutex> session_lock(io_mutex);
    if (req.method() == http::verb::post) {
      StoreAttachment(runtime, req, res);
      return;
    }
    ServeAttachment(runtime, QueryValue(std::string(query), "id"), res);
    return;
  }

  if (target == "/api/speech") {
    const Admission admission = Admit(Audience::kAnyone, peer);
    if (admission != Admission::kAllowed) {
      SendRefusal(res, admission, target);
      return;
    }
    if (req.method() != http::verb::post) {
      res.result(http::status::method_not_allowed);
      res.prepare_payload();
      return;
    }
    try {
      const boost::json::value body = ParseBody(req);
      std::lock_guard<std::mutex> session_lock(io_mutex);
      if (!body.is_object() || !json::HasKey(body, "text") || !body.at("text").is_string()) {
        throw std::system_error{errc::invalid_body, "Missing or invalid 'text'"};
      }
      const std::string wav = llm::Speak(runtime.CurrentModelBinding(), runtime.Http(),
                                         std::string(body.at("text").as_string()));
      res.set(http::field::content_type, "audio/wav");
      res.body() = wav;
      res.prepare_payload();
    } catch (const std::system_error& e) {
      SendError(res, ErrorStatus(e), e.what());
    } catch (const boost::system::system_error& e) {
      SendError(res, 400, e.what());
    }
    return;
  }

  if (target == "/api/transcribe") {
    const Admission admission = Admit(Audience::kAnyone, peer);
    if (admission != Admission::kAllowed) {
      SendRefusal(res, admission, target);
      return;
    }
    if (req.method() != http::verb::post) {
      res.result(http::status::method_not_allowed);
      res.prepare_payload();
      return;
    }
    try {
      TranscribeAudio(runtime, req, res);
    } catch (const std::system_error& e) {
      SendError(res, ErrorStatus(e), e.what());
    }
    return;
  }

  for (const Route& route : HttpRoutes()) {
    if (target != route.target || req.method() != route.method) continue;

    const Admission admission = Admit(route.audience, peer);
    if (admission != Admission::kAllowed) {
      SendRefusal(res, admission, route.target);
      return;
    }

    Call call{.query = std::string(query), .runtime = runtime, .address = peer, .loopback = IsLoopback(peer), .port = port};

    try {
      const boost::json::value body = route.has_body ? ParseBody(req) : boost::json::value{};
      std::lock_guard<std::mutex> session_lock(io_mutex);
      SendJson(res, route.status, Wrap(route.key, route.handler(call, body)));
    } catch (const std::system_error& e) {
      SendError(res, ErrorStatus(e), e.what());
    } catch (const boost::system::system_error& e) {
      // A body that is not JSON reaches the route as the parser raised it: the caller's
      // request is what failed, and the words are the parser's own.
      SendError(res, 400, e.what());
    }
    return;
  }

  res.result(http::status::not_found);
  res.prepare_payload();
}

}  // namespace pu::serve::detail
