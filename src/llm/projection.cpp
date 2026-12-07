// SPDX-License-Identifier: GPL-3.0-only
#include "pu/error/errc.hpp"
#include "pu/error/classify.hpp"
#include <system_error>
#include "pu/llm/projection.hpp"

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/llm/llm_types.hpp"
#include "pu/llm/protocol_spec.hpp"

#include <array>
#include <cstddef>

namespace pu::llm {

namespace {

struct RequestToolCall {
  std::string id;
  std::string name;
  boost::json::value arguments;
};

RequestToolCall ReadRequestToolCall(const boost::json::value& call) {
  RequestToolCall out;
  out.id = json::ValueOrDefault<std::string>(call, "id", "");
  const boost::json::value& function = call.at("function");
  out.name = json::ValueOrDefault<std::string>(function, "name", "");
  out.arguments =
      json::ValueOrDefault<boost::json::value>(function, "arguments", boost::json::object{});
  return out;
}

std::string ProjectRole(const std::string& role, RoleNaming naming) {
  if (naming == RoleNaming::kAsStored) return role;
  if (role == kUserRole || role == kAssistantRole || role == kSystemRole || role == kToolRole) {
    return role;
  }
  return kUserRole;
}

boost::json::value ProjectArguments(const boost::json::value& arguments,
                                    ToolArgumentsEncoding encoding) {
  if (encoding == ToolArgumentsEncoding::kJsonString) {
    return arguments.is_object() || arguments.is_array()
               ? boost::json::value(boost::json::serialize(arguments))
               : arguments;
  }
  if (!arguments.is_string()) return arguments;
  std::optional<boost::json::value> parsed =
      json::TryParse(boost::json::value_to<std::string>(arguments));
  return parsed ? std::move(*parsed) : arguments;
}

boost::json::value ProjectToolCalls(const boost::json::value& tool_calls,
                                    const ProviderCapabilities& capabilities) {
  boost::json::array projected;
  for (const boost::json::value& call : tool_calls.as_array()) {
    if (!json::HasKey(call, "function") || !call.at("function").is_object()) {
      projected.push_back(call);
      continue;
    }
    const RequestToolCall record = ReadRequestToolCall(call);

    boost::json::value entry = boost::json::object{};
    if (json::HasKey(call, "id")) entry.as_object()["id"] = call.at("id");
    if (capabilities.tool_calls_carry_type) entry.as_object()["type"] = "function";
    entry.as_object()["function"] = boost::json::value{
        {"name", record.name},
        {"arguments", ProjectArguments(record.arguments, capabilities.tool_arguments)},
    };
    projected.push_back(std::move(entry));
  }
  return projected;
}

}  // namespace

std::string ProjectReasoningText(const std::vector<ReasoningBlock>& blocks) {
  std::string text;
  for (const ReasoningBlock& block : blocks) {
    if (!text.empty() && !block.text.empty()) text += "\n";
    text += block.text;
  }
  return text;
}

boost::json::value ProjectReasoning(const std::vector<ReasoningBlock>& blocks) {
  boost::json::array projected;
  for (const ReasoningBlock& block : blocks) {
    if (!block.raw.is_null()) {
      projected.push_back(block.raw);
      continue;
    }
    boost::json::object out = {{"text", block.text}};
    if (!block.signature.empty()) out["signature"] = block.signature;
    projected.push_back(std::move(out));
  }
  return projected;
}

namespace {

std::string PayloadOf(const ContentBlock& block, const PayloadLookup& lookup) {
  if (block.HasPayload()) return block.data;
  if (lookup) {
    std::string payload = lookup(block);
    if (!payload.empty()) return payload;
  }
  throw std::system_error{errc::not_supported, "the attachment '" + (block.name.empty() ? block.media_type : block.name) +
                       "' is no longer in the store, so this turn cannot send it. Run the "
                       "command that read it again, or start a new conversation"};
}

std::string DataUrl(const ContentBlock& block, const PayloadLookup& lookup) {
  return "data:" + block.media_type + ";base64," + text::EncodeBase64(PayloadOf(block, lookup));
}

boost::json::array OpenAIContent(const ChatMessage& message, const PayloadLookup& lookup) {
  boost::json::array blocks;
  for (const ContentBlock& block : message.content) {
    switch (block.kind) {
      case BlockKind::kText:
        blocks.push_back(boost::json::value{{"type", "text"}, {"text", block.text}});
        break;
      case BlockKind::kImage:
        blocks.push_back(boost::json::value{
            {"type", "image_url"},
            {"image_url", boost::json::object{{"url", DataUrl(block, lookup)}}},
        });
        break;
      case BlockKind::kFile:
        throw std::system_error{errc::not_supported, "a file attachment cannot be sent to this vendor: it has no "
                             "document block, and the block list is where a file would go. "
                             "Remove the file from the message, or use a vendor that carries "
                             "one"};
    }
  }
  if (blocks.empty()) blocks.push_back(boost::json::value{{"type", "text"}, {"text", ""}});
  return blocks;
}

}  // namespace

boost::json::value ProjectMessage(const ChatMessage& message,
                                  const ProviderCapabilities& capabilities,
                                  const PayloadLookup& lookup) {
  const std::string role = ProjectRole(message.role, capabilities.role_naming);
  const bool has_tool_calls = message.HasToolCalls();
  const bool has_reasoning = !message.reasoning.empty();
  const bool has_attachments = HasAttachment(message.content);

  boost::json::value projected = {{"role", role}};

  if (has_tool_calls && !capabilities.allows_content_with_tool_calls) {
    projected.as_object()["content"] = boost::json::value();
  } else if (!has_attachments) {
    projected.as_object()["content"] = message.Text();
  } else if (capabilities.attachments == AttachmentFormat::kChatCompletionsBlocks) {
    projected.as_object()["content"] = OpenAIContent(message, lookup);
  } else if (capabilities.attachments == AttachmentFormat::kOllamaNativeImages) {
    projected.as_object()["content"] = message.Text();
    boost::json::array images;
    for (const ContentBlock& block : message.content) {
      switch (block.kind) {
        case BlockKind::kText:
          break;
        case BlockKind::kImage:
          images.push_back(boost::json::value(text::EncodeBase64(PayloadOf(block, lookup))));
          break;
        case BlockKind::kFile:
          throw std::system_error{errc::not_supported, "a file attachment cannot be sent to this vendor: it carries "
                               "pictures beside a string and nothing else. Remove the file from "
                               "the message, or use a vendor with a document block"};
      }
    }
    if (!images.empty()) projected.as_object()["images"] = std::move(images);
  } else if (capabilities.attachments == AttachmentFormat::kMessagesBlocks) {
    throw std::system_error{errc::not_supported, "this vendor's attachment protocol is not built here yet"};
  } else {
    throw std::system_error{errc::not_supported, "this vendor takes no attachments. Remove the attachment, or switch "
                         "to a vendor that carries one"};
  }

  if (has_reasoning && role == kAssistantRole && capabilities.echoes_reasoning) {
    boost::json::value& slot = projected.as_object()[capabilities.reasoning_field];
    if (capabilities.reasoning_carriage == ReasoningCarriage::kText) {
      slot = ProjectReasoningText(message.reasoning);
    } else {
      slot = ProjectReasoning(message.reasoning);
    }
  }

  if (role == kToolRole) {
    if (capabilities.sends_tool_name) {
      projected.as_object()["tool_name"] = message.tool_name;
    }
    if (!capabilities.omits_empty_tool_call_id || !message.tool_call_id.empty()) {
      projected.as_object()["tool_call_id"] = message.tool_call_id;
    }
  }

  if (has_tool_calls) {
    projected.as_object()["tool_calls"] = ProjectToolCalls(message.tool_calls, capabilities);
  }

  return projected;
}

boost::json::array ProjectMessages(std::span<const ChatMessage> history,
                                   const ProviderCapabilities& capabilities,
                                   const PayloadLookup& lookup) {
  boost::json::array messages;
  messages.reserve(history.size());
  for (const ChatMessage& message : history) {
    messages.push_back(ProjectMessage(message, capabilities, lookup));
  }
  return messages;
}

namespace {

using KeySink = std::function<void(std::string_view path, std::string_view key)>;

void EmitKeys(const boost::json::object& object, std::string_view path, const KeySink& on_key) {
  for (const auto& member : object) on_key(path, member.key());
}

void EmitKeys(const boost::json::object& object, std::string_view path, std::string_view member,
              const KeySink& on_key) {
  EmitKeys(object, std::string(path) + "." + std::string(member), on_key);
}

void WalkReply(const boost::json::object& frame, const ReplyShape& shape, const KeySink& on_key) {
  EmitKeys(frame, "top-level", on_key);

  if (!shape.list.empty()) {
    const auto list = frame.find(shape.list);
    if (list != frame.end() && list->value().is_array() && !list->value().as_array().empty()) {
      if (const boost::json::object* entry = list->value().as_array().at(0).if_object()) {
        EmitKeys(*entry, shape.whole, on_key);
        for (std::string_view container : shape.either) {
          const auto piece = entry->find(container);
          if (piece != entry->end() && piece->value().is_object()) {
            EmitKeys(piece->value().as_object(), "delta", on_key);
            break;
          }
        }
      }
    }
  }

  for (std::string_view container : shape.containers) {
    const auto piece = frame.find(container);
    if (piece == frame.end() || !piece->value().is_object()) continue;
    const boost::json::object& object = piece->value().as_object();
    EmitKeys(object, container, on_key);
    if (container != shape.deepening) continue;
    for (const auto& member : object) {
      if (!member.value().is_object()) continue;
      on_key(container, member.key());
      EmitKeys(member.value().as_object(), container, member.key(), on_key);
    }
  }
}

}  // namespace

void ForEachReplyKeyAtPath(const boost::json::value& j, model::Protocol protocol,
                           const std::function<void(std::string_view, std::string_view)>& on_key) {
  if (!on_key) return;
  const boost::json::object* frame = j.if_object();
  if (frame == nullptr) return;
  WalkReply(*frame, ProtocolSpecs()[static_cast<std::size_t>(protocol)].reply, on_key);
}

}  // namespace pu::llm
