// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/projection.hpp"

#include "pu/core/json.hpp"
#include "pu/core/text.hpp"
#include "pu/llm/llm_types.hpp"

#include <array>
#include <cstddef>

namespace pu::llm {

namespace {

// A tool call as a request carries it: an id, a name and the arguments blob, with no status.
// The session's record adds where the call got to, which is not a thing a provider is told.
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
  // A stored argument blob that is not JSON is echoed as the string it is: the gateway that
  // wrote it is the one that will read it back.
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

boost::json::value OllamaThinkValue(ThinkingLevel level) {
  if (level == ThinkingLevel::kNone) return false;
  return ThinkingLevelName(level);
}

namespace {

// A block's bytes, or a refusal. An attachment whose buffer was evicted cannot be sent, and
// sending an empty one would be a picture the model reads as blank rather than as missing.
std::string PayloadOf(const ContentBlock& block, const PayloadLookup& lookup) {
  if (block.HasPayload()) return block.data;
  if (lookup) {
    std::string payload = lookup(block);
    if (!payload.empty()) return payload;
  }
  throw RequestRefused("the attachment '" + (block.name.empty() ? block.media_type : block.name) +
                       "' is no longer in the store, so this turn cannot send it. Run the "
                       "command that read it again, or start a new conversation");
}

std::string DataUrl(const ContentBlock& block, const PayloadLookup& lookup) {
  // `base64` in the header is a promise about what follows it, and the store holds bytes. Every
  // provider decodes this part, so an unencoded picture is a request no gateway accepts.
  return "data:" + block.media_type + ";base64," + text::EncodeBase64(PayloadOf(block, lookup));
}

// OpenAI's content-block list: text blocks for the words, an `image_url` for a picture, and a
// text block naming the file for anything else. That wire has no document block, so a file is
// carried as what it is -- text with a heading that says where it came from -- and a binary
// body is refused rather than mangled into a string.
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
        throw RequestRefused("a file attachment cannot be sent to this gateway: it has no "
                             "document block, and the block list is where a file would go. "
                             "Remove the file from the message, or use a gateway that carries "
                             "one");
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
    // The overwhelming case, and it stays one string: a gateway that receives a block list for
    // a message made only of words is one more shape to be wrong about, and some of them refuse
    // it.
    projected.as_object()["content"] = message.Text();
  } else if (capabilities.attachments == AttachmentWire::kOpenAIContentBlocks) {
    projected.as_object()["content"] = OpenAIContent(message, lookup);
  } else if (capabilities.attachments == AttachmentWire::kOllamaImages) {
    // Ollama keeps the words a string and takes the pictures beside them. A file has no place
    // here at all, so it is refused rather than folded into the string as if it were text.
    projected.as_object()["content"] = message.Text();
    boost::json::array images;
    for (const ContentBlock& block : message.content) {
      switch (block.kind) {
        case BlockKind::kText:
          break;
        case BlockKind::kImage:
          // This wire names no encoding: `images` is an array of base64 strings by
          // definition, so the bytes are encoded here as they are for a data URL.
          images.push_back(boost::json::value(text::EncodeBase64(PayloadOf(block, lookup))));
          break;
        case BlockKind::kFile:
          throw RequestRefused("a file attachment cannot be sent to this gateway: it carries "
                               "pictures beside a string and nothing else. Remove the file from "
                               "the message, or use a gateway with a document block");
      }
    }
    if (!images.empty()) projected.as_object()["images"] = std::move(images);
  } else if (capabilities.attachments == AttachmentWire::kAnthropicBlocks) {
    // Anthropic's block list is built by its own provider, which has its own translation for
    // tool calls; a message that reaches here with that wire named is a misconfiguration rather
    // than a conversation.
    throw RequestRefused("this gateway's attachment wire is not built here yet");
  } else {
    // A product that takes no attachment at all. Said plainly, and with no advice to remove the
    // file: the file is not the mistake, the gateway is.
    throw RequestRefused("this gateway takes no attachments. Remove the attachment, or switch "
                         "to a gateway that carries one");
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

// Which members of a reply frame hold something worth filing, and under which name.
//
// Every wire states the same thing differently, but says it the same way each time: the keys
// at the top level are part of the answer, and the interesting half of an event is an object
// under a member whose name says which event it came from. So a wire is the list of those
// members, plus the two places where they do not arrive in one step.
struct ReplyShape {
  // The members whose contents are filed under the member's own name.
  std::span<const std::string_view> containers{};
  // The optional member that holds an array, the first object of which is filed under
  // `whole` and whose reply lives in the first of `either`. OpenAI splits `choices[0]` into
  // a `delta` while streaming and a `message` once, so a reader takes whichever arrived.
  std::string_view list{};
  std::string_view whole{};
  std::span<const std::string_view> either{};
  // A member whose own sub-members each name a path of their own, for a wire that nests one
  // level below the counts. `usage.prompt_tokens_details` is filed that way.
  std::string_view deepening{};
};

constexpr std::string_view kOpenAIContainers[] = {"usage"};
constexpr std::string_view kOpenAIEither[] = {"delta", "message"};
constexpr std::string_view kOllamaContainers[] = {"message"};
constexpr std::string_view kAnthropicContainers[] = {"message", "delta", "content_block",
                                                     "usage", "error"};
constexpr std::string_view kResponsesContainers[] = {"item", "response", "usage"};

// OpenAI's reply: `choices[0]` carries the answer, and `usage` the counts, whose nested
// members each name a path of their own.
constexpr ReplyShape kOpenAIReply{
    .containers = kOpenAIContainers,
    .list = "choices",
    .whole = "choice",
    .either = kOpenAIEither,
    .deepening = "usage",
};

// Ollama files everything at the top level, and the answer rides in `message`.
constexpr ReplyShape kOllamaReply{.containers = kOllamaContainers};

// Anthropic never puts the reply, the counts and the block metadata on one frame, so each
// arrives under the member naming its own event.
constexpr ReplyShape kAnthropicReply{.containers = kAnthropicContainers};

// Responses states the event's kind at the top level and nests the interesting half under
// `item` or `response`; an item that carries the answer states its own `usage` inside it.
constexpr ReplyShape kResponsesReply{.containers = kResponsesContainers, .deepening = "item"};

// One row per protocol value, indexed by the value itself. A table rather than a switch because
// a switch on a value nobody added a case for silently does nothing: the report a wrong frame is
// wanted for would be the one report that came back empty, with nothing to say why. The array is
// sized by its initialisers rather than by the count, so that a protocol added to the enum
// without a row here leaves the two unequal and the assert below fails the build.
constexpr auto kReplyShapes = std::to_array<ReplyShape>({
    kOpenAIReply,
    kOllamaReply,
    kAnthropicReply,
    kResponsesReply,
});
static_assert(std::size(kReplyShapes) == model::kWireProtocolCount,
              "a protocol without a reply shape reads its reply as nothing");
static_assert(static_cast<std::size_t>(model::WireProtocol::kOpenAI) == 0,
              "kReplyShapes orders the protocols by their enum values");
static_assert(static_cast<std::size_t>(model::WireProtocol::kResponses) == 3,
              "kReplyShapes orders the protocols by their enum values");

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
    // A member that nests one level further, filed at the path that reaches it.
    for (const auto& member : object) {
      if (!member.value().is_object()) continue;
      on_key(container, member.key());
      EmitKeys(member.value().as_object(), container, member.key(), on_key);
    }
  }
}

}  // namespace

void ForEachReplyKeyAtPath(const boost::json::value& j, model::WireProtocol protocol,
                           const std::function<void(std::string_view, std::string_view)>& on_key) {
  if (!on_key) return;
  const boost::json::object* frame = j.if_object();
  if (frame == nullptr) return;
  WalkReply(*frame, kReplyShapes[static_cast<std::size_t>(protocol)], on_key);
}

}  // namespace pu::llm
