// SPDX-License-Identifier: GPL-3.0-only


#include "pu/core/platform.hpp"

#include <spdlog/spdlog.h>

#include <atomic>
#include <cerrno>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>

#include "pu/core/text.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <unistd.h>
#endif

namespace pu::platform {

namespace {

#ifndef _WIN32
std::string StartedAtTicks(const std::string& stat_line) {
  const std::size_t close = stat_line.rfind(')');
  if (close == std::string::npos) return {};
  std::istringstream rest(stat_line.substr(close + 1));
  std::string field;
  for (int index = 3; index <= 22; ++index) {
    if (!(rest >> field)) return {};
  }
  return field;
}
#endif

}  // namespace

CancellationSource& ShutdownToken() {
  static CancellationSource source = MakeCancellationSource();
  return source;
}

void SetupSignalHandler() {
#ifdef _WIN32
  if (!SetConsoleCtrlHandler(
          [](unsigned long type) {
            if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
              ShutdownToken().Request();
              return TRUE;
            }
            return FALSE;
          },
          TRUE)) {
    spdlog::warn("SetConsoleCtrlHandler failed");
  }
#else
  struct sigaction sa {};
  sa.sa_handler = [](int) {
    ShutdownToken().Request();
  };
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, nullptr);
#endif
}

bool ShutdownRequested() { return ShutdownToken().Token().IsCancelled(); }

std::string OsName() {
#ifdef _WIN32
  return "Windows";
#else
  std::ifstream release("/etc/os-release");
  std::string line;
  while (std::getline(release, line)) {
    if (line.rfind("PRETTY_NAME=", 0) == 0) {
      std::string name{text::Trim(line.substr(std::string("PRETTY_NAME=").size()))};
      if (name.size() >= 2 && name.front() == '"' && name.back() == '"') {
        name = name.substr(1, name.size() - 2);
      }
      if (!name.empty()) return name;
    }
  }
  return "unknown";
#endif
}

int CurrentProcessId() {
#ifdef _WIN32
  return static_cast<int>(GetCurrentProcessId());
#else
  return static_cast<int>(::getpid());
#endif
}

std::string ProcessStartToken(int pid) {
  if (pid <= 0) return {};
#if defined(_WIN32)
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                               static_cast<DWORD>(pid));
  if (process == nullptr) return {};
  FILETIME created{}, exited{}, kernel{}, user{};
  std::string stamp;
  if (GetProcessTimes(process, &created, &exited, &kernel, &user) != 0) {
    ULARGE_INTEGER ticks{};
    ticks.LowPart = created.dwLowDateTime;
    ticks.HighPart = created.dwHighDateTime;
    stamp = std::to_string(ticks.QuadPart);
  }
  CloseHandle(process);
  return stamp;
#else
  std::ifstream file("/proc/" + std::to_string(pid) + "/stat");
  if (!file.is_open()) return {};
  std::string line;
  std::getline(file, line);
  return StartedAtTicks(line);
#endif
}

bool ProcessRunning(int pid) {
  if (pid <= 0) return false;
#ifdef _WIN32
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                               static_cast<DWORD>(pid));
  if (process == nullptr) return false;
  DWORD exit_code = 0;
  const bool alive = GetExitCodeProcess(process, &exit_code) != 0 && exit_code == STILL_ACTIVE;
  CloseHandle(process);
  return alive;
#else
  errno = 0;
  if (::kill(static_cast<pid_t>(pid), 0) == 0) return true;
  return errno == EPERM;
#endif
}

bool StdinIsTerminal() {
#ifdef _WIN32
  HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
  if (input == nullptr || input == INVALID_HANDLE_VALUE) return false;
  DWORD mode = 0;
  return GetConsoleMode(input, &mode) != 0;
#else
  return ::isatty(STDIN_FILENO) != 0;
#endif
}

std::pair<bool, std::string> ReadLineWithDefault(const std::string& prompt,
                                                 const std::string& initial) {
  std::cerr << prompt;
  if (!initial.empty()) std::cerr << " [" << initial << ']';
  std::cerr << ": ";
  std::cerr.flush();

  std::string line;
  if (!std::getline(std::cin, line)) return {false, initial};
  return {true, line.empty() ? initial : line};
}

std::string FromConsoleOutput(std::string_view text) {
#ifdef _WIN32
  UINT code_page = GetConsoleOutputCP();

  int wide_len = MultiByteToWideChar(code_page, 0, text.data(),
                                     static_cast<int>(text.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(wide_len), L'\0');
  MultiByteToWideChar(code_page, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                      wide_len);

  int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_len, nullptr, 0, nullptr,
                                     nullptr);
  std::string utf8(static_cast<size_t>(utf8_len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_len, utf8.data(), utf8_len, nullptr,
                      nullptr);
  return utf8;
#else
  return text::SanitizeUtf8(text);
#endif
}

std::string FromPipedOutput(std::string_view text) {
#ifdef _WIN32
  UINT code_page = GetACP();

  int wide_len = MultiByteToWideChar(code_page, 0, text.data(),
                                     static_cast<int>(text.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(wide_len), L'\0');
  MultiByteToWideChar(code_page, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                      wide_len);

  int utf8_len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_len, nullptr, 0, nullptr,
                                     nullptr);
  std::string utf8(static_cast<size_t>(utf8_len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), wide_len, utf8.data(), utf8_len, nullptr,
                      nullptr);
  return utf8;
#else
  return text::SanitizeUtf8(text);
#endif
}

}  // namespace pu::platform

namespace pu {

std::filesystem::path ResolveWorkspacePath(const std::filesystem::path& root,
                                           const std::string& configured_path) {
  const auto path = configured_path.empty() ? std::filesystem::path(".")
                                            : std::filesystem::path(configured_path);
  return path.is_absolute() ? path : root / path;
}

}  // namespace pu
