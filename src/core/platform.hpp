// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "pu/core/cancellation.hpp"
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace pu {

std::filesystem::path ResolveWorkspacePath(const std::filesystem::path& root,
                                           const std::string& configured_path);

}  // namespace pu

namespace pu::platform {

std::string FromConsoleOutput(std::string_view text);

std::string FromPipedOutput(std::string_view text);

void SetupSignalHandler();

bool ShutdownRequested();

// The host OS name, for text that has to name the shell it describes.
std::string OsName();

CancellationSource& ShutdownToken();

int CurrentProcessId();
bool ProcessRunning(int pid);

bool StdinIsTerminal();

std::pair<bool, std::string> ReadLineWithDefault(const std::string& prompt,
                                                 const std::string& initial);

std::string ProcessStartToken(int pid);

}  // namespace pu::platform
