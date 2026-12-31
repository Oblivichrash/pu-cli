// SPDX-License-Identifier: GPL-3.0-only
#include "mcp/stdio_transport.hpp"

#include "pu/core/platform.hpp"

#include <spdlog/spdlog.h>
#include <cstring>
#include <cerrno>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <processthreadsapi.h>
#include <fileapi.h>
#include <handleapi.h>
#include <synchapi.h>
#else
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <csignal>
#include <poll.h>
#endif

namespace pu::mcp {

#ifndef _WIN32
namespace {

constexpr int kReapAttempts = 100;
constexpr int kReapWaitMs = 20;

constexpr int kReadPollMs = 100;

}  // namespace
#endif

#ifdef _WIN32

namespace {

DWORD WINAPI ReaderThreadProc(LPVOID param) {
  auto* ctx = static_cast<StdioTransport::ReaderContext*>(param);

  char buf[4096];
  std::string leftover;

  while (ctx->running->load(std::memory_order_acquire)) {
    DWORD bytes_read = 0;
    BOOL ok = ReadFile(ctx->stdout_read, buf, sizeof(buf) - 1, &bytes_read, nullptr);
    if (!ok || bytes_read == 0) {
      DWORD err = GetLastError();
      if (err == ERROR_BROKEN_PIPE || err == ERROR_NO_DATA) break;
      if (err == ERROR_OPERATION_ABORTED || err == ERROR_INVALID_HANDLE) break;
      spdlog::error("MCP stdout ReadFile failed: {}", err);
      break;
    }

    buf[bytes_read] = '\0';
    std::string chunk(buf, bytes_read);

    size_t pos = 0;
    while ((pos = chunk.find('\n')) != std::string::npos) {
      std::string line = leftover + chunk.substr(0, pos);
      chunk.erase(0, pos + 1);
      leftover.clear();
      if (!line.empty() && ctx->on_message) {
        ctx->on_message(platform::FromPipedOutput(line));
      }
    }
    leftover += chunk;
  }

  if (!leftover.empty() && ctx->on_message) {
    ctx->on_message(platform::FromPipedOutput(leftover));
  }

  ctx->running->store(false, std::memory_order_release);
  return 0;
}

std::string BuildCommandLine(const std::string& command, const std::vector<std::string>& args) {
  auto quote = [](const std::string& s) -> std::string {
    if (s.find_first_of(" \"\t\n\v") == std::string::npos) return s;
    std::string escaped;
    escaped.reserve(s.size() + 4);
    escaped += '"';
    for (char c : s) {
      if (c == '"')
        escaped += "\\\"";
      else
        escaped += c;
    }
    escaped += '"';
    return escaped;
  };

  std::string cmdline = quote(command);
  for (const auto& a : args) {
    cmdline += ' ';
    cmdline += quote(a);
  }
  return cmdline;
}

}  // namespace

StdioTransport::StdioTransport(const std::string& command, const std::vector<std::string>& args)
    : command_(command), args_(args) {}

StdioTransport::~StdioTransport() { Stop(); }

bool StdioTransport::SpawnProcess() {
  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  sa.lpSecurityDescriptor = nullptr;

  HANDLE child_stdin_read = INVALID_HANDLE_VALUE;
  HANDLE child_stdin_write = INVALID_HANDLE_VALUE;
  HANDLE child_stdout_read = INVALID_HANDLE_VALUE;
  HANDLE child_stdout_write = INVALID_HANDLE_VALUE;
  HANDLE child_stderr_read = INVALID_HANDLE_VALUE;
  HANDLE child_stderr_write = INVALID_HANDLE_VALUE;

  auto close_handles = [&]() {
    for (HANDLE h : {child_stdin_read, child_stdin_write, child_stdout_read, child_stdout_write,
                     child_stderr_read, child_stderr_write}) {
      if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
  };

  if (!CreatePipe(&child_stdin_read, &child_stdin_write, &sa, 0)) {
    spdlog::error("CreatePipe (stdin) failed: {}", GetLastError());
    return false;
  }
  if (!SetHandleInformation(child_stdin_write, HANDLE_FLAG_INHERIT, 0)) {
    spdlog::error("SetHandleInformation (stdin write) failed: {}", GetLastError());
    close_handles();
    return false;
  }

  if (!CreatePipe(&child_stdout_read, &child_stdout_write, &sa, 0)) {
    spdlog::error("CreatePipe (stdout) failed: {}", GetLastError());
    close_handles();
    return false;
  }
  if (!SetHandleInformation(child_stdout_read, HANDLE_FLAG_INHERIT, 0)) {
    spdlog::error("SetHandleInformation (stdout read) failed: {}", GetLastError());
    close_handles();
    return false;
  }

  if (!CreatePipe(&child_stderr_read, &child_stderr_write, &sa, 0)) {
    spdlog::error("CreatePipe (stderr) failed: {}", GetLastError());
    close_handles();
    return false;
  }
  if (!SetHandleInformation(child_stderr_read, HANDLE_FLAG_INHERIT, 0)) {
    spdlog::error("SetHandleInformation (stderr read) failed: {}", GetLastError());
    close_handles();
    return false;
  }

  STARTUPINFOA si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = child_stdin_read;
  si.hStdOutput = child_stdout_write;
  si.hStdError = child_stderr_write;

  PROCESS_INFORMATION pi{};
  const std::string cmdline = BuildCommandLine(command_, args_);
  std::vector<char> mutable_cmdline(cmdline.begin(), cmdline.end());
  mutable_cmdline.push_back('\0');

  BOOL ok = CreateProcessA(nullptr, mutable_cmdline.data(), nullptr, nullptr, TRUE, 0, nullptr,
                           nullptr, &si, &pi);
  if (!ok) {
    spdlog::error("CreateProcess failed for '{}': {}", command_, GetLastError());
    close_handles();
    return false;
  }

  CloseHandle(child_stdin_read);
  CloseHandle(child_stdout_write);
  CloseHandle(child_stderr_write);
  CloseHandle(pi.hThread);

  stdin_write_ = child_stdin_write;
  stdout_read_ = child_stdout_read;
  stderr_read_ = child_stderr_read;
  process_handle_ = pi.hProcess;
  return true;
}

bool StdioTransport::Start(MessageCallback on_message) {
  if (running_) return true;
  on_message_ = std::move(on_message);
  if (!SpawnProcess()) return false;
  running_ = true;
  reader_context_ = std::make_unique<ReaderContext>();
  reader_context_->stdout_read = stdout_read_;
  reader_context_->running = &running_;
  reader_context_->on_message = on_message_;

  reader_thread_handle_ = CreateThread(nullptr, 0, ReaderThreadProc, reader_context_.get(), 0,
                                       nullptr);
  if (reader_thread_handle_ == nullptr) {
    spdlog::error("CreateThread for the MCP reader failed: {}", GetLastError());
    reader_context_.reset();
    running_ = false;
    return false;
  }
  return true;
}

void StdioTransport::Stop() {
  running_ = false;

  if (stdin_write_ != INVALID_HANDLE_VALUE) {
    CloseHandle(stdin_write_);
    stdin_write_ = INVALID_HANDLE_VALUE;
  }

  if (reader_thread_handle_ != INVALID_HANDLE_VALUE) {
    WaitForSingleObject(reader_thread_handle_, 3000);
    CloseHandle(reader_thread_handle_);
    reader_thread_handle_ = INVALID_HANDLE_VALUE;
    reader_context_.reset();
  }

  if (stdout_read_ != INVALID_HANDLE_VALUE) {
    CloseHandle(stdout_read_);
    stdout_read_ = INVALID_HANDLE_VALUE;
  }
  if (stderr_read_ != INVALID_HANDLE_VALUE) {
    CloseHandle(stderr_read_);
    stderr_read_ = INVALID_HANDLE_VALUE;
  }
  if (process_handle_ != INVALID_HANDLE_VALUE) {
    DWORD wait_result = WaitForSingleObject(process_handle_, 3000);
    if (wait_result == WAIT_TIMEOUT) {
      spdlog::warn("MCP process did not exit after its pipes closed; terminating");
      TerminateProcess(process_handle_, 1);
      wait_result = WaitForSingleObject(process_handle_, 3000);
      if (wait_result == WAIT_TIMEOUT) {
        spdlog::warn("MCP process did not exit after TerminateProcess");
      }
    }
    CloseHandle(process_handle_);
    process_handle_ = INVALID_HANDLE_VALUE;
  }
}

bool StdioTransport::WriteLine(const std::string& line) {
  if (stdin_write_ == INVALID_HANDLE_VALUE) return false;
  std::string out = line + "\n";
  DWORD written = 0;
  BOOL ok = WriteFile(stdin_write_, out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
  if (!ok || written != static_cast<DWORD>(out.size())) {
    spdlog::error("MCP WriteFile failed: {}", GetLastError());
    return false;
  }
  return true;
}

#else  // _WIN32

StdioTransport::StdioTransport(const std::string& command, const std::vector<std::string>& args)
    : command_(command), args_(args) {}

StdioTransport::~StdioTransport() { Stop(); }

bool StdioTransport::SpawnProcess() {
  int stdin_pipe[2], stdout_pipe[2];
  if (pipe(stdin_pipe) == -1 || pipe(stdout_pipe) == -1) {
    spdlog::error("pipe() failed: {}", strerror(errno));
    return false;
  }

  pid_ = fork();
  if (pid_ == -1) {
    spdlog::error("fork() failed: {}", strerror(errno));
    close(stdin_pipe[0]);
    close(stdin_pipe[1]);
    close(stdout_pipe[0]);
    close(stdout_pipe[1]);
    return false;
  }

  if (pid_ == 0) {
    // Own process group: Stop() signals the group, never the caller's, so a
    // recycled pid can only ever match this server's own children.
    setpgid(0, 0);

    dup2(stdin_pipe[0], STDIN_FILENO);
    dup2(stdout_pipe[1], STDOUT_FILENO);
    close(stdin_pipe[1]);
    close(stdout_pipe[0]);
    close(stdin_pipe[0]);
    close(stdout_pipe[1]);

    std::vector<const char*> exec_argv;
    exec_argv.push_back(command_.c_str());
    for (const auto& a : args_) exec_argv.push_back(a.c_str());
    exec_argv.push_back(nullptr);

    execvp(command_.c_str(), const_cast<char* const*>(exec_argv.data()));
    const std::string message = "mcp: cannot run '" + command_ + "': " + strerror(errno) + "\n";
    (void)!write(STDERR_FILENO, message.data(), message.size());
    _exit(127);
  }

  // Closing the race with the child, which does the same setpgid before exec.
  if (pid_ > 0) setpgid(pid_, pid_);

  close(stdin_pipe[0]);
  close(stdout_pipe[1]);
  stdin_fd_ = stdin_pipe[1];
  stdout_fd_ = stdout_pipe[0];
  return true;
}

bool StdioTransport::Start(MessageCallback on_message) {
  if (running_) return true;
  on_message_ = std::move(on_message);
  if (!SpawnProcess()) return false;
  running_ = true;
  reader_thread_ = std::thread(&StdioTransport::ReaderLoop, this);
  return true;
}

void StdioTransport::Stop() {
  const pid_t child = pid_;
  pid_ = -1;
  running_ = false;

  if (stdin_fd_ != -1) {
    ::close(stdin_fd_);
    stdin_fd_ = -1;
  }

  if (reader_thread_.joinable()) reader_thread_.join();
  if (stdout_fd_ != -1) {
    ::close(stdout_fd_);
    stdout_fd_ = -1;
  }

  if (child <= 0) return;

  // ECHILD means someone else already reaped it, so the pid belongs to no one
  // we started and must not be signalled.
  auto wait_for_exit = [child] {
    for (int i = 0; i < kReapAttempts; ++i) {
      const pid_t reaped = waitpid(child, nullptr, WNOHANG);
      if (reaped == child) return true;
      if (reaped == -1) {
        if (errno == EINTR) continue;
        if (errno == ECHILD) return true;
        break;
      }
      ::usleep(kReapWaitMs * 1000);
    }
    return false;
  };

  if (wait_for_exit()) return;

  spdlog::warn("MCP server {} did not close on stdin; terminating it", child);
  kill(-child, SIGTERM);
  if (wait_for_exit()) return;

  spdlog::warn("MCP server {} ignored SIGTERM; killing it", child);
  kill(-child, SIGKILL);
  while (waitpid(child, nullptr, 0) == -1 && errno == EINTR) {}
}

void StdioTransport::ReaderLoop() {
  char buffer[4096];
  std::string leftover;
  const int fd = stdout_fd_;

  while (running_.load(std::memory_order_acquire)) {
    struct pollfd waiting = {fd, POLLIN, 0};
    const int ready = ::poll(&waiting, 1, kReadPollMs);
    if (ready == -1) {
      if (errno == EINTR) continue;
      break;
    }
    if (ready == 0) continue;  // nothing to read yet; the flag is checked at the top

    const ssize_t n = read(fd, buffer, sizeof(buffer) - 1);
    if (n <= 0) {
      if (n == -1 && errno == EINTR) continue;
      break;
    }
    buffer[n] = '\0';
    std::string chunk(buffer, n);
    size_t pos = 0;
    while ((pos = chunk.find('\n')) != std::string::npos) {
      std::string line = leftover + chunk.substr(0, pos);
      chunk.erase(0, pos + 1);
      leftover.clear();
      if (!line.empty() && on_message_) {
        on_message_(platform::FromPipedOutput(line));
      }
    }
    leftover += chunk;
  }
  running_ = false;
}

bool StdioTransport::WriteLine(const std::string& line) {
  if (stdin_fd_ == -1) return false;
  std::string out = line + "\n";
  ssize_t written = write(stdin_fd_, out.c_str(), out.size());
  return (written == static_cast<ssize_t>(out.size()));
}

#endif  // _WIN32

}  // namespace pu::mcp
