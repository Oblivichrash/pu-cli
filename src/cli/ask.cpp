// SPDX-License-Identifier: GPL-3.0-only
#include "pu/cli/cli.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "pu/core/platform.hpp"
#include "pu/runtime/answer.hpp"
#include "pu/runtime/runtime.hpp"

#include "cli/cli_output.hpp"
#include "cli/cli_status.hpp"

namespace pu::cli {

namespace {

std::string MediaTypeOf(const std::filesystem::path& path) {
  const std::string ext = path.extension().string();
  if (ext == ".png") return "image/png";
  if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
  if (ext == ".gif") return "image/gif";
  if (ext == ".webp") return "image/webp";
  if (ext == ".bmp") return "image/bmp";
  if (ext == ".txt" || ext == ".md" || ext == ".log") return "text/plain";
  if (ext == ".pdf") return "application/pdf";
  if (ext == ".json") return "application/json";
  return {};
}

std::optional<Runtime::Attachment> ReadAttachment(const std::string& named) {
  const bool from_stdin = named == "-";
  std::ifstream file;
  if (from_stdin) {
  } else {
    file.open(std::filesystem::path(named), std::ios::binary);
    if (!file.is_open()) return std::nullopt;
  }
  std::istream& in = from_stdin ? std::cin : file;
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (bytes.empty()) return std::nullopt;

  Runtime::Attachment attachment;
  if (!from_stdin) {
    const std::filesystem::path path(named);
    attachment.media_type = MediaTypeOf(path);
    attachment.name = path.filename().string();
  }
  attachment.bytes = std::move(bytes);
  attachment.kind = attachment.media_type.rfind("image/", 0) == 0 ? BlockKind::kImage
                                                                  : BlockKind::kFile;
  return attachment;
}

}  // namespace

int RunAsk(const std::string& prompt, Runtime& runtime, bool show_usage,
           const std::vector<std::string>& attachments) {
  std::vector<Runtime::Attachment> carried;
  carried.reserve(attachments.size());
  for (const std::string& named : attachments) {
    std::optional<Runtime::Attachment> attachment = ReadAttachment(named);
    if (!attachment) {
      std::cerr << "cannot attach '" << named << "': it is missing, unreadable or empty\n";
      return status::kUsage;
    }
    carried.push_back(std::move(*attachment));
  }
  return WithInitializedRuntime(
      runtime,
      [&] {
        detail::CliOutput output;
        ExecutionResult result =
            runtime.ProcessInput(prompt, platform::ShutdownToken().Token(), output,
                                 platform::ShutdownToken().Token(), std::move(carried), false);
        output.Finish();
        ::pu::runtime::PrintAnswer(result, std::cout);
        detail::PrintFailure(result);
        detail::PrintNotice(result);
        if (show_usage) detail::PrintUsage(result);
        return detail::StatusForAsk(result);
      },
true);
}

namespace {

int RunChatWithAgent(Runtime& runtime, std::vector<Runtime::Attachment> first);

}  // namespace

int RunChat(Runtime& runtime, const std::vector<std::string>& attachments) {
  std::vector<Runtime::Attachment> carried;
  carried.reserve(attachments.size());
  for (const std::string& named : attachments) {
    std::optional<Runtime::Attachment> attachment = ReadAttachment(named);
    if (!attachment) {
      std::cerr << "cannot attach '" << named << "': it is missing, unreadable or empty\n";
      return status::kUsage;
    }
    carried.push_back(std::move(*attachment));
  }

  return RunChatWithAgent(runtime, std::move(carried));
}

namespace {

int RunChatWithAgent(Runtime& runtime, std::vector<Runtime::Attachment> first) {
  return WithInitializedRuntime(runtime, [&] {
    const config::AgentEntry& active = runtime.ActiveAgent();
    std::string agent_info = "Connected to agent: " + active.name;
    if (!active.description.empty()) agent_info += " (" + active.description + ")";
    if (platform::StdinIsTerminal()) {
      std::cerr << agent_info << "\n";
      std::cerr << "Type /help for available commands.\n";
    }

    std::string input;
    while (std::cout << "> " << std::flush, std::getline(std::cin, input)) {
      if (input.empty()) continue;

      if (input == "/exit" || input == "/quit") break;

      try {
        detail::CliOutput output;
        ExecutionResult result =
            runtime.ProcessInput(input, platform::ShutdownToken().Token(), output,
                                 platform::ShutdownToken().Token(), std::move(first));
        output.Finish();
        first.clear();
        ::pu::runtime::PrintAnswer(result, std::cout);
        detail::PrintFailure(result);
        detail::PrintNotice(result);
      } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
      }
    }
    std::cout << "\nGoodbye!\n";
    return status::kOk;
  });
}

}  // namespace

}  // namespace pu::cli
