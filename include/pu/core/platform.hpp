// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "pu/core/base.hpp"

namespace pu::platform {

std::string FromConsoleOutput(std::string_view text);

std::string FromPipedOutput(std::string_view text);

void SetupSignalHandler();

bool ShutdownRequested();

CancelToken& ShutdownToken();

int CurrentProcessId();
bool ProcessRunning(int pid);

bool StdinIsTerminal();

std::pair<bool, std::string> ReadLineWithDefault(const std::string& prompt,
                                                 const std::string& initial);

std::string ProcessStartToken(int pid);

}  // namespace pu::platform
