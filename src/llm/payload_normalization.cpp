// SPDX-License-Identifier: GPL-3.0-only
#include "llm/payload_normalization.hpp"

#include "pu/core/json.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <set>
#include <utility>

namespace pu::llm {
namespace {

std::string Lower(std::string_view text) {
  std::string out(text);
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return out;
}

bool IsNumber(const boost::json::value* value) { return value != nullptr && value->is_number(); }

long long AsInteger(const boost::json::value& value) {
  if (value.is_int64()) return value.as_int64();
  if (value.is_double()) return static_cast<long long>(value.as_double());
  return 0;
}

bool PositiveInteger(const boost::json::value* value) {
  if (!IsNumber(value)) return false;
  const double number = value->to_number<double>();
  return number > 0 && static_cast<double>(static_cast<long long>(number)) == number;
}

void NormalizeMaxTokens(boost::json::object& body) {
  const auto alias = body.find("max_completion_tokens");
  if (alias != body.end()) {
    if (!body.contains("max_tokens") && PositiveInteger(&alias->value())) {
      body["max_tokens"] = static_cast<std::int64_t>(AsInteger(alias->value()));
    }
    body.erase("max_completion_tokens");
  }

  const auto cap = body.find("max_tokens");
  if (cap == body.end() || !IsNumber(&cap->value())) return;
  const std::string model = json::ValueOrDefault<std::string>(body, "model", "");
  if (Lower(model).find("gpt-") == std::string::npos) return;
  if (AsInteger(cap->value()) < 16) body["max_tokens"] = 16;
}

void NormalizeToolChoice(boost::json::object& body) {
  const auto choice = body.find("tool_choice");
  if (choice == body.end()) return;
  const boost::json::value& value = choice->value();

  if (value.is_string()) {
    if (Lower(boost::json::value_to<std::string>(value)) == "none") {
      body.erase("tool_choice");
      body.erase("tools");
      body.erase("functions");
    }
    return;
  }

  const boost::json::object* object = value.if_object();
  if (object == nullptr) {
    body.erase("tool_choice");
    return;
  }
  const std::string type = Lower(json::ValueOrDefault<std::string>(value, "type", ""));
  if (type == "none") {
    body.erase("tool_choice");
    body.erase("tools");
    body.erase("functions");
  } else if (type == "auto" || type == "required") {
    body["tool_choice"] = type;
  } else if (type == "function") {
    std::string name = json::ValueOrDefault<std::string>(value, "name", "");
    const auto function = object->find("function");
    if (name.empty() && function != object->end() && function->value().is_object()) {
      name = json::ValueOrDefault<std::string>(function->value(), "name", "");
    }
    body["tool_choice"] = name.empty() ? boost::json::value("auto")
                                       : boost::json::value(std::move(name));
  } else {
    body.erase("tool_choice");
  }
}

std::string Role(const boost::json::value& message) {
  return json::ValueOrDefault<std::string>(message, "role", "");
}

std::string StringField(const boost::json::value& value, std::string_view key) {
  return json::ValueOrDefault<std::string>(value, key, "");
}

bool HasToolCalls(const boost::json::value& message) {
  if (!message.is_object()) return false;
  const auto calls = message.as_object().find("tool_calls");
  return calls != message.as_object().end() && calls->value().is_array() &&
         !calls->value().as_array().empty();
}

std::set<std::string> ToolCallIds(const boost::json::value& message) {
  std::set<std::string> ids;
  if (!HasToolCalls(message)) return ids;
  for (const boost::json::value& call : message.at("tool_calls").as_array()) {
    const std::string id = StringField(call, "id");
    if (!id.empty()) ids.insert(id);
  }
  return ids;
}

bool EmptyContent(const boost::json::value& message) {
  if (!message.is_object()) return true;
  const auto content = message.as_object().find("content");
  if (content == message.as_object().end() || content->value().is_null()) return true;
  if (content->value().is_string()) return content->value().as_string().empty();
  if (content->value().is_array()) return content->value().as_array().empty();
  return false;
}

std::string ReasoningContent(const boost::json::value& message) {
  if (!message.is_object()) return {};
  return StringField(message, "reasoning_content");
}

void MergeReasoningContent(boost::json::value& target, const boost::json::value& source) {
  const std::string added = ReasoningContent(source);
  if (added.empty()) return;
  const std::string existing = ReasoningContent(target);
  target.as_object()["reasoning_content"] =
      existing.empty() ? added : existing + "\n" + added;
}

void MergeAdjacentToolCalls(boost::json::array& messages) {
  boost::json::array out;
  for (const boost::json::value& message : messages) {
    if (!out.empty()) {
      boost::json::value& previous = out.back();
      if (Role(previous) == "assistant" && Role(message) == "assistant" &&
          HasToolCalls(previous) && HasToolCalls(message) &&
          EmptyContent(previous) && EmptyContent(message)) {
        boost::json::array& calls = previous.at("tool_calls").as_array();
        for (const boost::json::value& call : message.at("tool_calls").as_array()) {
          calls.push_back(call);
        }
        MergeReasoningContent(previous, message);
        continue;
      }
      if (Role(previous) == "assistant" && Role(message) == "assistant" &&
          HasToolCalls(previous) && !HasToolCalls(message) && EmptyContent(previous) &&
          message.as_object().contains("content") &&
          message.at("content").is_string() && !message.at("content").as_string().empty()) {
        previous.as_object()["content"] = message.at("content");
        MergeReasoningContent(previous, message);
        continue;
      }
    }
    out.push_back(message);
  }
  messages = std::move(out);
}

void RepackToolResultBlocks(boost::json::array& messages) {
  boost::json::array out;
  for (std::size_t i = 0; i < messages.size();) {
    const boost::json::value& message = messages[i];
    out.push_back(message);
    if (!HasToolCalls(message)) {
      ++i;
      continue;
    }

    const std::set<std::string> wanted = ToolCallIds(message);
    std::size_t cursor = i + 1;
    boost::json::array results;
    boost::json::array between;
    while (cursor < messages.size()) {
      const boost::json::value& candidate = messages[cursor];
      if (Role(candidate) == "assistant" && HasToolCalls(candidate)) break;
      if (Role(candidate) == "tool") {
        const std::string id = StringField(candidate, "tool_call_id");
        if (!id.empty() && wanted.contains(id)) {
          results.push_back(candidate);
          ++cursor;
          continue;
        }
        break;
      }
      between.push_back(candidate);
      ++cursor;
    }

    if (!results.empty()) {
      for (const boost::json::value& result : results) out.push_back(result);
      for (const boost::json::value& message : between) out.push_back(message);
      i = cursor;
      continue;
    }
    ++i;
  }
  messages = std::move(out);
}

void CleanupOrphanToolCalls(boost::json::array& messages) {
  std::set<std::string> call_ids;
  std::set<std::string> result_ids;
  std::set<std::string> bad_names;

  for (const boost::json::value& message : messages) {
    if (Role(message) == "assistant" && HasToolCalls(message)) {
      for (const boost::json::value& call : message.at("tool_calls").as_array()) {
        const std::string id = StringField(call, "id");
        if (id.empty()) continue;
        call_ids.insert(id);
        if (call.is_object()) {
          const auto function = call.as_object().find("function");
          if (function != call.as_object().end() && function->value().is_object() &&
              function->value().as_object().contains("name")) {
            const std::string name =
                StringField(function->value(), "name");
            if (std::all_of(name.begin(), name.end(), [](unsigned char c) {
                  return std::isspace(c);
                })) {
              bad_names.insert(id);
            }
          }
        }
      }
    }
    if (Role(message) == "tool") {
      const std::string id = StringField(message, "tool_call_id");
      if (!id.empty()) result_ids.insert(id);
    }
  }

  for (boost::json::value& message : messages) {
    if (Role(message) != "assistant" || !HasToolCalls(message)) continue;
    boost::json::array kept;
    for (const boost::json::value& call : message.at("tool_calls").as_array()) {
      const std::string id = StringField(call, "id");
      if (!id.empty() && result_ids.contains(id) && !bad_names.contains(id)) {
        kept.push_back(call);
      }
    }
    if (kept.empty()) {
      message.as_object().erase("tool_calls");
    } else {
      message.as_object()["tool_calls"] = std::move(kept);
    }
  }

  boost::json::array out;
  for (const boost::json::value& message : messages) {
    if (Role(message) == "tool") {
      const std::string id = StringField(message, "tool_call_id");
      if (id.empty() || !call_ids.contains(id) || bad_names.contains(id)) continue;
    }
    out.push_back(message);
  }
  messages = std::move(out);
}

void NormalizeMessages(boost::json::array& messages) {
  boost::json::array out;
  for (const boost::json::value& message_value : messages) {
    boost::json::value message = message_value;
    boost::json::object* object = message.if_object();
    if (object == nullptr) {
      out.push_back(std::move(message));
      continue;
    }

    if (const auto role = object->find("role"); role != object->end() && role->value().is_string()) {
      if (Lower(boost::json::value_to<std::string>(role->value())) == "developer") {
        role->value() = "system";
      }
    }

    const auto content = object->find("content");
    if (content != object->end() && content->value().is_array()) {
      boost::json::array parts;
      for (const boost::json::value& part : content->value().as_array()) {
        const boost::json::object* obj = part.if_object();
        if (obj == nullptr) {
          parts.push_back(part);
          continue;
        }
        const std::string type = Lower(json::ValueOrDefault<std::string>(part, "type", ""));
        if (type == "reasoning_text" || type == "reasoning") continue;
        if (type == "image_url") {
          auto copy = boost::json::value(part);
          if (const auto image = copy.as_object().find("image_url");
              image != copy.as_object().end() && image->value().is_string() && !image->value().as_string().empty()) {
            const std::string url = boost::json::value_to<std::string>(image->value());
            image->value() = boost::json::object{{"url", url}};
          }
          parts.push_back(std::move(copy));
          continue;
        }
        parts.push_back(part);
      }

      if (parts.empty() && !HasToolCalls(message)) continue;
      object->at("content") = std::move(parts);
    }
    out.push_back(std::move(message));
  }
  messages = std::move(out);
  MergeAdjacentToolCalls(messages);
  RepackToolResultBlocks(messages);
  CleanupOrphanToolCalls(messages);
}

}  // namespace

boost::json::value NormalizeChatPayload(boost::json::value request) {
  boost::json::object* body = request.if_object();
  if (body == nullptr) return request;

  NormalizeMaxTokens(*body);
  if (!body->contains("stream_options")) {
    (*body)["stream_options"] = boost::json::object{{"include_usage", true}};
  }
  NormalizeToolChoice(*body);
  if (const auto messages = body->find("messages");
      messages != body->end() && messages->value().is_array()) {
    NormalizeMessages(messages->value().as_array());
  }
  return request;
}

}  // namespace pu::llm
