// SPDX-License-Identifier: GPL-3.0-only
#include "pu/core/content.hpp"
#include "pu/core/logging.hpp"
#include "pu/core/json.hpp"

#include <spdlog/spdlog.h>
#include <spdlog/async.h>
#include <spdlog/details/thread_pool.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/rotating_file_sink.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace pu {

namespace {

std::filesystem::path g_workspace_root;

}  // namespace

void SetWorkspaceRoot(const std::filesystem::path& root) {
  g_workspace_root = root;
}

std::filesystem::path WorkspaceRoot() {
  return g_workspace_root.empty() ? std::filesystem::current_path() : g_workspace_root;
}

std::filesystem::path LogDir() {
  if (const char* env = std::getenv("PU_HOME")) {
    return std::filesystem::path(env) / "logs";
  }

  return WorkspaceRoot() / ".pu" / "logs";
}

namespace {

thread_local std::string g_request_id;
thread_local std::string g_tool_name;
thread_local int64_t g_duration_ms = -1;

bool g_logging_initialized = false;

std::string JsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

std::string FormatTimestamp(const std::chrono::system_clock::time_point& tp) {
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(tp.time_since_epoch());
  auto secs = std::chrono::duration_cast<std::chrono::seconds>(ms);
  auto ms_part = (ms - secs).count();
  std::time_t t = std::chrono::system_clock::to_time_t(tp);
  std::tm tm_buf{};
#ifdef _WIN32
  gmtime_s(&tm_buf, &t);
#else
  gmtime_r(&t, &tm_buf);
#endif
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm_buf);
  std::ostringstream oss;
  oss << buf << '.' << std::setw(3) << std::setfill('0') << ms_part << 'Z';
  return oss.str();
}

}  // namespace

namespace json {

namespace {

// What a value actually is, for the warning a type mismatch raises. A product that changes a
// field's shape is a fact worth seeing; a field that is simply absent is not.
const char* KindName(const value& j) {
  if (j.is_null()) return "null";
  if (j.is_bool()) return "a bool";
  if (j.is_number()) return "a number";
  if (j.is_string()) return "a string";
  if (j.is_array()) return "an array";
  if (j.is_object()) return "an object";
  return "a value";
}

}  // namespace

void WarnFieldType(boost::json::string_view key, const value& j) {
  spdlog::warn("field '{}' carries {} and is read as another type; it is not used",
               std::string(key), KindName(j));
}

void WarnArrayItem(boost::json::string_view key, const value& item) {
  spdlog::warn("array '{}' carries an item that is {} ; it is skipped", std::string(key),
               KindName(item));
}

}  // namespace json

void BeginRequest() { g_request_id = uuid::Generate(); }
void ClearLogRequestId() { g_request_id.clear(); }
void SetLogToolName(const std::string& tool_name) { g_tool_name = tool_name; }
void ClearLogToolName() { g_tool_name.clear(); }
void SetLogDurationMs(int64_t duration_ms) { g_duration_ms = duration_ms; }
void ClearLogDurationMs() { g_duration_ms = -1; }

void JsonLogFormatter::format(const spdlog::details::log_msg& msg, spdlog::memory_buf_t& dest) {
  std::string out = "{";
  out += "\"timestamp\":\"" + FormatTimestamp(msg.time) + "\",";
  auto level_view = spdlog::level::to_string_view(msg.level);
  out += "\"level\":\"" + std::string(level_view.data(), level_view.size()) + "\",";
  if (!g_request_id.empty()) out += "\"request_id\":\"" + JsonEscape(g_request_id) + "\",";
  if (!g_tool_name.empty()) out += "\"tool_name\":\"" + JsonEscape(g_tool_name) + "\",";
  if (g_duration_ms >= 0) out += "\"duration_ms\":" + std::to_string(g_duration_ms) + ",";
  out += "\"message\":\"" + JsonEscape(std::string(msg.payload.data(), msg.payload.size())) + "\"";
  out += "}\n";
  dest.append(out.data(), out.data() + out.size());
}

std::unique_ptr<spdlog::formatter> JsonLogFormatter::clone() const {
  return std::make_unique<JsonLogFormatter>();
}

const std::shared_ptr<spdlog::details::thread_pool>& LogThreadPool() {
  static const std::shared_ptr<spdlog::details::thread_pool> pool = [] {
    if (auto existing = spdlog::thread_pool()) return existing;
    spdlog::init_thread_pool(8192, 1);
    return spdlog::thread_pool();
  }();
  return pool;
}

namespace {

// Loggers registered through KeepAlive live for the whole process; the vector
// exists so a caller that never stores the handle still does not lose it.
std::vector<std::shared_ptr<spdlog::logger>> g_kept_loggers;

}  // namespace

void KeepAlive(std::shared_ptr<spdlog::logger> logger) {
  if (logger) g_kept_loggers.push_back(std::move(logger));
}

void InitLogging(const std::string& log_level) {
  spdlog::level::level_enum level = spdlog::level::info;
  if (!log_level.empty()) {
    if (log_level == "trace")
      level = spdlog::level::trace;
    else if (log_level == "debug")
      level = spdlog::level::debug;
    else if (log_level == "info")
      level = spdlog::level::info;
    else if (log_level == "warn")
      level = spdlog::level::warn;
    else if (log_level == "error")
      level = spdlog::level::err;
    else if (log_level == "critical")
      level = spdlog::level::critical;
  }

  std::vector<spdlog::sink_ptr> sinks;

  auto console_sink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
  console_sink->set_level(spdlog::level::err);
  sinks.push_back(console_sink);

  std::filesystem::path log_dir = LogDir();
  std::filesystem::create_directories(log_dir);
  auto file_sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
      (log_dir / "pu.log").string(), 1024 * 1024 * 5, 3);
  file_sink->set_level(level);
  sinks.push_back(file_sink);

  const char* json_env = std::getenv("PU_LOG_JSON");
  bool use_json = json_env && std::string(json_env) == "1";

  std::shared_ptr<spdlog::logger> logger;
  if (use_json) {
    logger = std::make_shared<spdlog::logger>("pu", sinks.begin(), sinks.end());
  } else {
    logger = std::make_shared<spdlog::async_logger>("pu", sinks.begin(), sinks.end(),
                                                    LogThreadPool(),
                                                    spdlog::async_overflow_policy::block);
  }
  logger->set_level(level);
  logger->flush_on(spdlog::level::err);
  if (use_json) {
    logger->set_formatter(std::make_unique<JsonLogFormatter>());
  }
  std::shared_ptr<spdlog::logger> previous = spdlog::default_logger();
  spdlog::set_default_logger(logger);
  if (previous != logger) KeepAlive(std::move(previous));

  g_logging_initialized = true;
}

bool IsLoggingInitialized() { return g_logging_initialized; }

void FlushLogging() {
  if (auto logger = spdlog::default_logger()) logger->flush();
}

}  // namespace pu
