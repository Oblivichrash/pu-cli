// SPDX-License-Identifier: GPL-3.0-only
#include "llm/payload_normalization.hpp"

#include "pu/core/json.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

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

void NormalizeMessages(boost::json::array& messages) {
  for (boost::json::value& message_value : messages) {
    boost::json::object* message = message_value.if_object();
    if (message == nullptr) continue;

    if (const auto role = message->find("role"); role != message->end() && role->value().is_string()) {
      if (Lower(boost::json::value_to<std::string>(role->value())) == "developer") {
        role->value() = "system";
      }
    }

    const auto content = message->find("content");
    if (content == message->end() || !content->value().is_array()) continue;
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
    content->value() = std::move(parts);
  }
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
