// SPDX-License-Identifier: GPL-3.0-only
#include "serve/serve_internal.hpp"

#include <boost/beast.hpp>
#include <boost/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <condition_variable>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "pu/app/agent_summary.hpp"
#include "pu/config/agents.hpp"
#include "pu/config/serve_registry.hpp"
#include "pu/core/platform.hpp"
#include "pu/session/message.hpp"
#include "pu/core/base.hpp"
#include "pu/core/json.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/llm/projection.hpp"
#include "pu/llm/transcribe.hpp"
#include "pu/runtime/runtime.hpp"
#include "pu/session/session.hpp"
#include "pu/agent_tools/tool.hpp"

namespace pu::serve::detail {
namespace {

// One value out of a query string, read without decoding: a gateway name is a plain word, and
// the only parameter these handlers ask for is one. Absent or empty answers empty.
std::string QueryValue(const std::string& query, std::string_view name) {
  std::size_t at = 0;
  while (at < query.size()) {
    const std::size_t end = query.find('&', at);
    const std::string_view pair(query.data() + at,
                               (end == std::string::npos ? query.size() : end) - at);
    const std::size_t eq = pair.find('=');
    if (eq != std::string_view::npos && pair.substr(0, eq) == name) {
      return std::string(pair.substr(eq + 1));
    }
    if (end == std::string::npos) break;
    at = end + 1;
  }
  return {};
}

namespace beast = boost::beast;
namespace http = beast::http;

void SendJson(http::response<http::string_body>& res, unsigned status,
              const boost::json::value& jv) {
  res.result(status);
  res.set(http::field::content_type, "application/json");
  res.body() = boost::json::serialize(jv);
  res.prepare_payload();
}

void SendError(http::response<http::string_body>& res, unsigned status, std::string_view message) {
  SendJson(res, status, boost::json::object{{"success", false}, {"error", std::string(message)}});
}

unsigned ErrorStatus(const std::exception& e) {
  if (dynamic_cast<const NotFound*>(&e) != nullptr) return 404;
  if (dynamic_cast<const GenericError*>(&e) != nullptr) return 500;
  if (dynamic_cast<const RuntimeError*>(&e) != nullptr) return 400;
  return 500;
}

// The refusal a caller reads names which of the two questions it failed, because they are not
// the same problem: a route this server does not answer from that address, or a route it does
// not answer at all.
void SendRefusal(http::response<http::string_body>& res, Admission admission,
                 std::string_view target) {
  switch (admission) {
    case Admission::kAllowed:
      return;
    case Admission::kNotFromHere:
      SendError(res, 403, std::string(target) + " is answered on the machine the server runs on");
      return;
  }
}

const char* ViewStatus(session::ToolCallStatus status) {
  switch (status) {
    case session::ToolCallStatus::kCompleted:
      return "done";
    case session::ToolCallStatus::kInterrupted:
      return "interrupted";
    case session::ToolCallStatus::kPending:
      return "pending";
  }
  return "pending";
}

boost::json::value ParseBody(const http::request<http::string_body>& req) {
  if (req.body().empty()) return boost::json::object{};
  try {
    return boost::json::parse(req.body());
  } catch (const boost::system::system_error&) {
    throw RequestRefused("Invalid JSON");
  }
}

void RequireString(const boost::json::value& body, std::string_view key) {
  if (!json::HasKey(body, key) || !body.at(key).is_string()) {
    throw RequestRefused("Missing or invalid '" + std::string(key) + "'");
  }
}

// A page file is whatever the page directory holds, so a new web/*.js is served without a
// second list to remember. The name is checked, not the existence: a name that is not in
// the directory reaches ServeFile and takes its 404, and a name that is a path never does,
// because a plain name has no parent.
bool IsPageFile(std::string_view target) {
  if (target == "/") return true;
  const std::filesystem::path relative{std::string(target.substr(1))};
  if (relative.empty() || relative.has_parent_path() || relative.has_root_path()) return false;
  std::error_code ec;
  return std::filesystem::is_regular_file(std::filesystem::path(GetWebDir()) / relative, ec);
}

}  // namespace

// Declared ahead of IsPageFile, which asks what the page directory holds before ServeFile
// resolves it again for the read.
const std::string& GetWebDir();

std::filesystem::path ExecutableDir() {
#if defined(_WIN32)
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                            static_cast<DWORD>(buffer.size()));
    if (length == 0) return {};
    if (length < buffer.size()) {
      return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
    }
    buffer.resize(buffer.size() * 2);
  }
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::vector<char> buffer(size);
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) return {};
  std::error_code ec;
  auto resolved = std::filesystem::weakly_canonical(buffer.data(), ec);
  return ec ? std::filesystem::path(buffer.data()).parent_path() : resolved.parent_path();
#else
  std::error_code ec;
  auto resolved = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? std::filesystem::path{} : resolved.parent_path();
#endif
}

const std::string& GetWebDir() {
  // Re-read per call rather than cached under call_once: the answer names a directory
  // the caller may have just pointed PU_WEB_DIR at, and a value frozen at the first
  // request outlives the environment it was read from.
  static std::string dir;
  static std::mutex dir_mutex;
  std::lock_guard<std::mutex> lock(dir_mutex);
  {
    const char* env = std::getenv("PU_WEB_DIR");
    if (env && *env) {
      dir = env;
      return dir;
    }
    std::vector<std::filesystem::path> candidates;
    if (const std::filesystem::path exe_dir = ExecutableDir(); !exe_dir.empty()) {
      candidates.push_back(exe_dir / "web");
      candidates.push_back(exe_dir / ".." / "web");
      candidates.push_back(exe_dir / ".." / "share" / "pu" / "web");
    }
    candidates.push_back("./web");
    candidates.push_back("../share/pu/web");
    candidates.push_back("/usr/share/pu/web");
    candidates.push_back("/usr/local/share/pu/web");
    for (const auto& d : candidates) {
      if (std::filesystem::exists(d) && std::filesystem::is_directory(d)) {
        dir = d.string();
        return dir;
      }
    }
    dir = "./web";
  }
  return dir;
}

namespace {

// A stored attachment's bytes. An id the store no longer holds is a 404 rather than an empty
// body: a picture the reader cannot see and a picture that is blank are different answers, and
// only one of them is true.
void ServeAttachment(Runtime& runtime, const std::string& id,
                     http::response<http::string_body>& res) {
  const auto buffer = id.empty() ? nullptr : runtime.Pager().FindPayload(id);
  if (buffer == nullptr) {
    res.result(http::status::not_found);
    res.prepare_payload();
    return;
  }
  res.result(http::status::ok);
  res.body() = buffer->payload();
  res.set(http::field::content_type, buffer->media_type().empty() ? "application/octet-stream"
                                                                  : buffer->media_type());
  // Immutable by construction: a payload never changes once stored, and its id names this one.
  res.set(http::field::cache_control, "private, max-age=31536000, immutable");
  res.prepare_payload();
}

// The percent-escapes a header can carry and a name cannot. A filename arrives encoded because a
// header field cannot hold a newline or an unescaped quote; this turns it back into the name the
// reader chose, without pretending to be a full URL decoder -- there is no `+`-for-space rule in
// a header, and applying one here would rewrite a real `+` in a filename.
std::string PercentDecode(std::string_view text) {
  std::string decoded;
  decoded.reserve(text.size());
  for (std::size_t at = 0; at < text.size(); ++at) {
    if (text[at] == '%' && at + 2 < text.size()) {
      const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
      };
      const int high = hex(text[at + 1]);
      const int low = hex(text[at + 2]);
      if (high >= 0 && low >= 0) {
        decoded.push_back(static_cast<char>(high * 16 + low));
        at += 2;
        continue;
      }
    }
    decoded.push_back(text[at]);
  }
  return decoded;
}

// Stores the bytes a page sent and answers with the id that names them, which is all a later
// message keeps: the `run` frame carries ids, and `/api/attachment` above turns one back into
// bytes. The reply is JSON rather than a bare id so a refusal has somewhere to say why.
//
// What may be sent is the gateway's answer, not this function's: a gateway that takes no
// attachment refuses the turn and names one that does, and a type refused here that a gateway
// would have carried is a file the reader uploaded for nothing. The store keeps the bytes and
// says nothing about kinds; the bound it applies is per medium, so a recording and a screenshot
// are not held to one number.
void StoreAttachment(Runtime& runtime, const http::request<http::string_body>& req,
                     http::response<http::string_body>& res) {
  std::string type = req[http::field::content_type].empty()
                         ? std::string{}
                         : std::string(req[http::field::content_type]);
  // A browser sends `image/png`, but a caller that names a charset is still naming the same
  // kind, and `image/png; boundary=...` is not a different picture.
  if (const std::size_t semi = type.find(';'); semi != std::string::npos) {
    type.resize(semi);
  }
  // A page that sent no type at all said nothing it can be held to, and the projection reads a
  // block with an empty media type as one no gateway can carry. Named here, where the bytes
  // still have a caller to answer.
  if (type.empty()) type = "application/octet-stream";
  const std::string name = [&] {
    const auto& field = req[http::field::content_disposition];
    if (field.empty()) return std::string{};
    // `filename="shot.png"`, which is the one parameter this reads. A name is a label a reader
    // sees, never a path anything opens, so quoting is enough.
    const std::string_view text(field.data(), field.size());
    const std::size_t at = text.find("filename=");
    if (at == std::string_view::npos) return std::string{};
    std::string_view value = text.substr(at + 9);
    if (!value.empty() && value.front() == '"') value = value.substr(1, value.rfind('"') - 1);
    // The page percent-encodes the name, because a header cannot carry a newline or a quote.
    // Decoded here so the caption the reader sees is the name they chose.
    return PercentDecode(value);
  }();

  // The store's own bound answers this: a body over its medium's bound comes back empty, and
  // a 413 says which limit it hit rather than storing something no provider would take.
  const auto stored = runtime.Pager().Attach(std::string(req.body()), type, name);
  if (stored == nullptr) {
    res.result(http::status::payload_too_large);
    res.body() = boost::json::serialize(boost::json::object{{
        "error", "That file is larger than this workspace's bound for " + type + " (" +
                     std::to_string(runtime.Pager().PayloadBound(type)) + " bytes)",
    }});
    res.set(http::field::content_type, "application/json");
    res.prepare_payload();
    return;
  }
  res.result(http::status::ok);
  res.body() = boost::json::serialize(
      boost::json::value{{"id", stored->id()}, {"media_type", type}, {"name", name}});
  res.set(http::field::content_type, "application/json");
  res.prepare_payload();
}

// Turns a recording into the words it holds.
//
// The page sends the audio itself, as bytes, for the same reason it sends an attachment that
// way: it has no JSON spelling for a megabyte of samples that is worth the encoding, and the
// content type already says what the container is. What comes back is the transcript as a
// string and nothing else — the recording is not stored, not attached to the message and not
// sent to the model. The turn that follows is the typed one it would have been anyway, which
// is the whole point of dictation: the reader saves keystrokes, not a channel.
void TranscribeAudio(Runtime& runtime, const http::request<http::string_body>& req,
                     http::response<http::string_body>& res) {
  std::string type = req[http::field::content_type].empty()
                         ? std::string{}
                         : std::string(req[http::field::content_type]);
  if (const std::size_t semi = type.find(';'); semi != std::string::npos) type.resize(semi);
  if (!type.starts_with("audio/")) {
    res.result(http::status::unsupported_media_type);
    res.body() = R"({"error":"Transcription takes recorded audio"})";
    res.set(http::field::content_type, "application/json");
    res.prepare_payload();
    return;
  }
  if (req.body().empty()) throw RequestRefused("No audio arrived");

  // The bound this medium is held to, which for a recording is the audio one: a route that
  // refused it against the picture bound would cut a minute of speech short for no reason. The
  // recording is not stored, so the bound it is checked against is read and not applied to a
  // payload -- which is why this asks the pager rather than looking one up.
  if (req.body().size() > runtime.Pager().PayloadBound(type)) {
    res.result(http::status::payload_too_large);
    res.body() = boost::json::serialize(boost::json::object{{
        "error", "That recording is larger than this workspace's bound for " + type + " (" +
                     std::to_string(runtime.Pager().PayloadBound(type)) + " bytes)",
    }});
    res.set(http::field::content_type, "application/json");
    res.prepare_payload();
    return;
  }

  // The language the page asked for, if it asked. The browser knows the reader's locale and
  // this does not, so a transcript in the wrong language is a fact the page can prevent and
  // the server cannot recover from.
  const std::string target = std::string(req.target());
  const std::size_t question = target.find('?');
  const std::string language =
      question == std::string::npos
          ? std::string{}
          : QueryValue(target.substr(question + 1), "language");

  std::string transcript;
  try {
    transcript = llm::Transcribe(runtime.CurrentBackend(), runtime.Http(), std::string(req.body()),
                                 type, language);
  } catch (const llm::TranscriptionUnavailable& e) {
    // Not a failure of this request: the backend in force is one that does not transcribe at
    // all. 501 says exactly that, and the page stops offering the microphone.
    SendError(res, 501, e.what());
    return;
  } catch (const llm::TranscriptionRefused& e) {
    // The route is there and the server would not use it — most often a model loaded without
    // an audio projector. 502, because the refusal came from the far side of this hop.
    SendError(res, 502, e.what());
    return;
  }

  SendJson(res, 200, boost::json::object{{"text", transcript}});
}

void ServeFile(const std::string& target, http::response<http::string_body>& res) {
  const std::filesystem::path base = GetWebDir();
  const std::filesystem::path path = base / (target == "/" ? "index.html" : target.substr(1));

  std::ifstream file(path, std::ios::binary);
  if (!file.is_open()) {
    res.result(http::status::not_found);
    res.prepare_payload();
    return;
  }
  std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  res.result(http::status::ok);
  res.body() = std::move(content);
  res.set(http::field::cache_control, "no-cache");
  const std::string extension = path.extension().string();
  if (extension == ".html")
    res.set(http::field::content_type, "text/html");
  else if (extension == ".css")
    res.set(http::field::content_type, "text/css");
  else if (extension == ".js")
    res.set(http::field::content_type, "application/javascript");
  else
    res.set(http::field::content_type, "application/octet-stream");
  res.prepare_payload();
}

// --- Session and conversation --------------------------------------------------------------

boost::json::array SettingsArray(Runtime& runtime);

boost::json::value HandleApiSession(Call& call, const boost::json::value&) {
  Runtime& runtime = call.runtime;
  auto session = runtime.DefaultSession();
  if (!session) throw GenericError("No active session");

  const model::Backend backend = runtime.CurrentBackend();
  boost::json::object body;
  body["agent_name"] = session->Spec().agent_name;
  // Named `gateway`, not `backend_type`: the rest of this file and `agents.json` call the
  // scheme a gateway, and a page that reads one word here and another everywhere else is a
  // page that has to be told twice.
  body["gateway"] = model::GatewayName(backend.gateway);
  body["backend_model"] = backend.model;
  body["backend_host"] = backend.host;
  // How much context the model holds, `0` when nobody stated one. The page draws its bar
  // against this and shows the count alone when it is absent, so a guess never becomes a fill.
  body["context_window"] = runtime.ContextWindow();
  body["thinking"] = ThinkingLevelName(backend.thinking);
  if (const auto override_level = runtime.ThinkingOverride()) {
    body["thinking_override"] = ThinkingLevelName(*override_level);
  }
  // The server answers with the name it goes by, because the page cannot derive it: the directory
  // it serves is a fact of this machine, and a path is not something a remote reader is handed.
  // The page that reached this port is the server that answers here, so `port` is what the page
  // already dialled and `name` is the label to draw over it.
  body["server"] = boost::json::object{
      {"name", config::WorkspaceLabel(runtime.WorkspaceRoot().string())},
      {"port", call.port},
  };
  // Every setting this build knows, with the value in force and where it came from; the two
  // fields above are the same answer in the shape older pages read.
  body["settings"] = SettingsArray(runtime);

  // What this conversation has spent so far. The counts are sums; a price is a sum only while
  // every turn that reported one reported it in the same unit, which is why `cost` can be
  // absent even when turns carried prices.
  body["usage_total"] = session::UsageLedger::ToJson(session->Usage().Total());
  boost::json::array tools;
  for (const std::string& name : runtime.Tools().ToolNames()) {
    tools.emplace_back(name);
  }
  body["tools"] = std::move(tools);
  return body;
}

boost::json::value HandleApiHistory(Call& call, const boost::json::value&) {
  boost::json::array turns;
  auto session = call.runtime.DefaultSession();
  if (!session) return turns;

  Conversation& conversation = session->Messages();
  const session::UsageLedger& conversation_usage = session->Usage();
  const std::vector<const session::MessageNode*> chain = conversation.Chain();
  for (size_t i = 0; i < chain.size(); ++i) {
    const session::MessageNode& node = *chain[i];
    const ChatMessage msg = session::RenderMessage(node, static_cast<int>(i) + 1);
    boost::json::value item = {
        {"id", msg.id},
        {"role", msg.role},
        {"content", msg.Text()},
        {"timestamp", msg.timestamp},
    };
    // What this message carries, beside the words rather than inside them: the page draws the
    // text it always drew and attaches the rest, so a reader of the field above is unaffected.
    for (const ContentBlock& block : msg.content) {
      if (block.IsText()) continue;
      boost::json::array& attached =
          item.as_object().contains("attachments")
              ? item.as_object()["attachments"].as_array()
              : (item.as_object()["attachments"] = boost::json::array()).as_array();
      attached.push_back(boost::json::value{
          {"kind", BlockKindName(block.kind)},
          {"media_type", block.media_type},
          {"name", block.name},
          {"source", block.source},
      });
    }
    if (msg.HasToolCalls()) {
      item.as_object()["tool_calls"] = msg.tool_calls;

      if (const auto* assistant = std::get_if<session::AssistantPayload>(&node.payload)) {
        boost::json::array statuses;
        for (const session::ToolCallRecord& record : assistant->tool_calls) {
          statuses.push_back(ViewStatus(record.status));
        }
        item.as_object()["tool_call_status"] = std::move(statuses);
      }
    }
    if (!msg.tool_call_id.empty()) item.as_object()["tool_call_id"] = msg.tool_call_id;
    if (!msg.tool_name.empty()) item.as_object()["tool_name"] = msg.tool_name;
    if (!msg.reasoning.empty()) {
      item.as_object()["reasoning"] = llm::ProjectReasoning(msg.reasoning);
    }

    if (msg.role == kToolRole) {
      const std::string text = msg.Text();
      const agent_tools::ToolResult parsed = agent_tools::ParseToolResult(text);
      item.as_object()["output"] = parsed.valid ? parsed.output : text;
      item.as_object()["error"] = parsed.error;
      // The same field the live frame carries, so a reloaded turn draws a page as a page.
      if (parsed.valid && !parsed.page.is_null()) item.as_object()["page"] = parsed.page;
    }

    // What this turn cost, beside it rather than inside it. Absent for a turn that recorded
    // nothing — a session from before usage was kept, or one whose provider reported none.
    if (const std::optional<session::TurnUsage> usage = conversation_usage.For(node.id)) {
      item.as_object()["usage"] = session::UsageLedger::ToJson(*usage);
    }

    turns.push_back(std::move(item));
  }
  return turns;
}

// The backend the agent speaks through now. What else it could speak through is not here: the
// gateways are this build's own table and the models belong to one gateway, so each is asked at
// its own address -- `/api/gateways`, `/api/models` -- by the menu that needs it, rather than
// carried along on every read of the backend in force.
boost::json::value BackendAsJson(Call& call) {
  const model::Backend current = call.runtime.CurrentBackend();
  boost::json::object body{
      {"gateway", model::GatewayName(current.gateway)},
      {"model", current.model},
      {"host", current.host},
      {"protocol", current.protocol ? std::string(model::ProtocolName(*current.protocol))
                                    : std::string()},
  };
  // The sampling settings travel with the backend because they are properties of it: a model
  // answers at a temperature, holds a context window. `null` is a setting nobody stated, which
  // is not the same as a zero and not the same as the provider's default either -- the form
  // shows the difference by leaving the box empty rather than at some number.
  body["temperature"] = current.temperature;
  body["max_tokens"] = current.max_tokens ? boost::json::value(*current.max_tokens) : boost::json::value();
  body["top_p"] = current.top_p ? boost::json::value(*current.top_p) : boost::json::value();
  body["seed"] = current.seed ? boost::json::value(*current.seed) : boost::json::value();
  body["context_window"] =
      current.context_window ? boost::json::value(*current.context_window) : boost::json::value();
  // The level the model answers at, named the way the page's menu names it: `auto` for "no level
  // of our own", which is the word the setting has always used on the protocol.
  body["thinking"] = current.thinking == ThinkingLevel::kServerDefault
                         ? std::string("auto")
                         : std::string(ThinkingLevelName(current.thinking));
  return body;
}

boost::json::value HandleApiBackend(Call& call, const boost::json::value&) {
  return BackendAsJson(call);
}

// What the gateway in force will carry, so a page can set what it offers before the file is
// chosen rather than after the turn is refused. Read from the gateway's table row, which is the
// one place the answer lives: a page that asked "is this OpenAI?" to decide whether to offer a
// document would be reading a proxy for the answer instead of the answer, and would be wrong the
// day two products on that protocol disagreed.
//
// `attachments` names the protocol; `kinds` is that protocol in the words a page uses for it, because
// "image" and "file" are the two things a message can carry and every protocol either has one or
// does not.
boost::json::value HandleApiCapabilities(Call& call, const boost::json::value&) {
  const model::Backend current = call.runtime.CurrentBackend();
  const model::AttachmentFormat protocol = model::RouteAttachments(current.gateway, current.ProtocolId());
  boost::json::array kinds;
  std::string name;
  switch (protocol) {
    case model::AttachmentFormat::kNone:
      name = "none";
      break;
    case model::AttachmentFormat::kChatCompletionsBlocks:
      // A content-block list with `image_url` and no document block: a picture arrives, a file
      // does not.
      name = "openai_blocks";
      kinds.emplace_back("image");
      kinds.emplace_back("text");
      break;
    case model::AttachmentFormat::kMessagesBlocks:
      name = "anthropic_blocks";
      kinds.emplace_back("image");
      kinds.emplace_back("text");
      kinds.emplace_back("file");
      break;
    case model::AttachmentFormat::kOllamaNativeImages:
      // The words stay a string and pictures ride beside them; a file has nowhere to go.
      name = "ollama_images";
      kinds.emplace_back("image");
      kinds.emplace_back("text");
      break;
  }
  // The one accept string a file picker wants, built here rather than in the page: a page that
  // assembled it would restate which kinds each protocol carries, and this is that fact's home.
  std::string accept;
  for (const boost::json::value& kind : kinds) {
    const std::string k = boost::json::value_to<std::string>(kind);
    if (!accept.empty()) accept += ",";
    if (k == "image") {
      accept += "image/*";
    } else if (k == "file") {
      accept += "application/pdf,application/json,text/*";
    } else {
      accept += "text/*";
    }
  }
  return boost::json::object{
      {"gateway", model::GatewayName(current.gateway)},
      {"attachments", name},
      {"kinds", std::move(kinds)},
      {"accept", accept},
  };
}

// Every gateway this build can speak through, in table order. The list is the code's own, so
// this asks a provider nothing.
//
// Each name arrives with the address that gateway is reached at by default. A reader switching
// from one gateway to another is switching products, and the address they were shown belonged to
// the gateway they just left: it is an address for a different vendor's endpoint, so keeping it in
// the box would post the new gateway's name to the old gateway's host. The default is what the
// box should hold until the reader says otherwise -- the same address the server would dial for
// that gateway if the file named none.
boost::json::value HandleApiGateways(Call&, const boost::json::value&) {
  boost::json::array gateways;
  boost::json::object routes;
  for (const model::Gateway& gateway : model::Gateways()) {
    const std::string name(gateway.name);
    gateways.emplace_back(name);
    boost::json::array variants;
    for (const model::RouteSpec& variant : gateway.routes) {
      // A route is the product's answer on one protocol. Its host belongs to that route, not to
      // the product as a whole: two routes of one product already sit on different bases.
      const auto& caps = llm::ProtocolSpecs()[static_cast<std::size_t>(variant.protocol)].capabilities;
      variants.emplace_back(boost::json::object{
          {"protocol", model::ProtocolName(variant.protocol)},
          {"host", std::string(variant.default_host)},
          {"capabilities", boost::json::object{
                               {"streaming", caps.streaming},
                               {"tool_calls", caps.tool_calls},
                               {"image_input", caps.image_input},
                               {"file_input", caps.file_input},
                               {"structured_output", caps.structured_output},
                               {"reasoning", caps.reasoning},
                               {"usage", caps.usage},
                               {"server_state", caps.server_state},
                           }},
      });
    }
    routes[name] = std::move(variants);
  }
  return boost::json::object{{"gateways", std::move(gateways)},
                             {"routes", std::move(routes)}};
}

// What one gateway serves, asked when the page opens the model list rather than once at load.
// The gateway is named by the request, so the answer is that gateway's catalogue and not the
// current backend's; the key is the one a turn would read from the environment, which keeps a
// key out of the page. A gateway that cannot be asked answers with no models and the reason,
// and the page falls back to typing a model name.
boost::json::value HandleApiModels(Call& call, const boost::json::value&) {
  const std::string gateway_name = QueryValue(call.query, "gateway");
  boost::json::array models;
  std::string error;
  const model::Gateway* gateway = model::FindGateway(gateway_name);
  if (gateway == nullptr) {
    error = "No gateway is named '" + gateway_name + "'.";
  } else {
    // The catalogue is per route: the routes of one product can hold different models, and an
    // unnamed route is the product's first.
    const std::string protocol_name = QueryValue(call.query, "protocol");
    std::optional<model::Protocol> protocol;
    if (!protocol_name.empty()) {
      protocol = model::ParseProtocol(protocol_name);
      if (!protocol) {
        return boost::json::object{
            {"gateway", gateway_name},
            {"models", std::move(models)},
            {"error", std::string(gateway_name) + " does not answer the '" + protocol_name + "' protocol"},
        };
      }
    }
    const std::string default_host = model::DefaultHostFor(gateway->id, protocol);
    model::Backend backend;
    backend.gateway = gateway->id;
    backend.protocol = protocol;
    // The address this gateway is actually reached at, which is the configured one when it is
    // already in force and the catalogue's default otherwise. Asking the default while the agent
    // file names another address would list nothing for a gateway that answers perfectly well,
    // and would spend the connect timeout learning it.
    const model::Backend current = call.runtime.CurrentBackend();
    const bool same_route = current.gateway == gateway->id && current.protocol == protocol;
    backend.host = same_route && !current.host.empty() ? current.host : default_host;
    // A configured address may still be a `${VAR}` placeholder; the file is where one is expanded,
    // and a placeholder is not an address to dial.
    if (backend.host.find("${") != std::string::npos) backend.host = default_host;
    // The key the listing is read with, from the variable the row names. A gateway whose key is
    // optional is not a special case here: an unset variable answers nullopt and the listing
    // goes out without one, which is what a server started without a key wants.
    backend.api_key = model::ApiKeyFromEnvironment(gateway->id);
    try {
      for (const model::ModelEntry& entry : llm::ListModels(backend, call.runtime.Http())) {
        boost::json::object item{{"id", entry.id}};
        if (!entry.label.empty()) item["label"] = entry.label;
        if (!entry.summary.empty()) item["summary"] = entry.summary;
        item["capabilities"] = boost::json::object{
            {"tools", entry.caps.supports_tools},
            {"images", entry.caps.supports_images},
            {"reasoning", entry.caps.supports_reasoning},
            {"only_reasoning", entry.caps.only_reasoning},
            {"effort", entry.caps.default_effort},
            {"max_input_tokens", entry.caps.max_input_tokens},
            {"credits", entry.caps.credits},
        };
        models.emplace_back(std::move(item));
      }
    } catch (const std::exception& e) {
      error = e.what();
    }
  }
  return boost::json::object{
      {"gateway", gateway_name},
      {"models", std::move(models)},
      {"error", error},
  };
}

// A host is a destination, so it has to name a scheme and a host and nothing else. `${VAR}` is
// allowed as it stands -- the file is where a variable is expanded, and a page that resolved it
// here would write this run's key into the agent file -- but the rest is checked now rather than
// at the first turn, because an address that cannot work is a mistake to answer at the press
// that made it.
std::string HostFromBody(const boost::json::value& body, const char* field = "host") {
  if (!json::HasKey(body, field)) return {};
  const boost::json::value& raw = body.at(field);
  if (raw.is_null()) return {};
  if (!raw.is_string()) throw RequestRefused(std::string("'") + field + "' must be a string");
  const std::string host = boost::json::value_to<std::string>(raw);
  if (host.empty()) return {};
  // A placeholder is left whole: it is not an address yet, and parsing it as one would refuse the
  // only spelling that lets a file name an environment rather than a literal.
  if (host.find("${") != std::string::npos) return host;
  if (host.find_first_of(" \t\r\n") != std::string::npos) {
    throw RequestRefused(std::string("'") + field + "' must not contain spaces");
  }
  if (host.rfind("http://", 0) != 0 && host.rfind("https://", 0) != 0) {
    throw RequestRefused(std::string("'") + field + "' must start with http:// or https://");
  }
  return host;
}

boost::json::value HandleApiSetBackend(Call& call, const boost::json::value& body) {
  const std::string gateway = json::ValueOrDefault<std::string>(body, "gateway", "");
  const std::string model = json::ValueOrDefault<std::string>(body, "model", "");
  if (gateway.empty()) throw RequestRefused("Missing 'gateway'");
  if (model.empty()) throw RequestRefused("Missing 'model'");
  const std::optional<model::GatewayId> id = model::ParseGatewayId(gateway);
  // The names, not only the fact that this one is wrong: the page lets a gateway be typed rather
  // than picked, and a box that was typed in is the one place a reader has to be told what the
  // list said -- the menu beside it is a suggestion, not a guard.
  if (!id) {
    throw RequestRefused("Unknown gateway: " + gateway + "; name one of " + model::GatewayNames());
  }
  // Absent and empty both mean "no address of its own", which is how the page asks for the
  // gateway's default back.
  const std::string host = HostFromBody(body);
  model::Backend next = call.runtime.CurrentBackend();
  // A product may answer more than one route; naming none keeps the route in force when the
  // product is the same and takes the product's first when it is not, which is exactly what a
  // menu that lists products does.
  std::optional<model::Protocol> protocol = next.gateway == *id ? next.protocol : std::nullopt;
  if (const std::string protocol_name = json::ValueOrDefault<std::string>(body, "protocol", ""); !protocol_name.empty()) {
    protocol = model::ParseProtocol(protocol_name);
    if (!protocol) {
      throw RequestRefused("Unknown protocol: " + protocol_name + "; name one of " + std::string(model::ProtocolNamesList()));
    }
  }
  const bool route_changed = next.gateway != *id || next.protocol != protocol;
  if (route_changed) {
    // The old route's address means nothing to a new one: a menu that swapped the scheme and
    // kept the address would point the new gateway at the old one's port.
    next.host = host.empty() ? model::DefaultHostFor(*id, protocol) : host;
  } else if (!host.empty()) {
    next.host = host;
  } else if (json::HasKey(body, "host")) {
    // An explicit empty host on the route already in force is the reader asking for the default
    // back, not a request that forgot the field.
    next.host = model::DefaultHostFor(*id, protocol);
  }
  next.gateway = *id;
  next.protocol = protocol;
  next.model = model;
  // The sampling settings, each one optional in the request for the same reason it is optional
  // in the file: absent leaves what is in force, an explicit null clears it back to the
  // provider's own default. They are read here rather than passed whole so a page cannot write
  // a field this endpoint does not own -- `api_key` and `response_schema` are not a form's to
  // set.
  //
  // One number is read by one shape of code below rather than five: the rule really is the same
  // rule each time, and it is the provider that differs. `clear` is what an explicit null means
  // for that field, and `acceptable` is the field's own range -- a field with no range passes a
  // checker that answers true, which is how `seed` stays unconstrained.
  const auto read_number = [&body](std::string_view key, auto clear, std::string_view message,
                                   auto acceptable, auto set) {
    const std::string name(key);
    if (!json::HasKey(body, name)) return;
    if (body.at(name).is_null()) {
      clear();
      return;
    }
    if (const std::optional<std::int64_t> want = json::OptionalOrDefault<std::int64_t>(body, name)) {
      if (!acceptable(*want)) throw RequestRefused((std::string("'") + name + "' ") + std::string(message));
      set(static_cast<int>(*want));
      return;
    }
    throw RequestRefused((std::string("'") + name + "' must be a number"));
  };
  const auto read_float = [&body](std::string_view key, std::string_view message,
                                  auto acceptable, auto set) {
    const std::string name(key);
    if (!json::HasKey(body, name)) return;
    if (body.at(name).is_null()) {
      set(0.7f);
      return;
    }
    if (const std::optional<double> want = json::OptionalOrDefault<double>(body, name)) {
      if (!acceptable(*want)) throw RequestRefused((std::string("'") + name + "' ") + std::string(message));
      set(static_cast<float>(*want));
      return;
    }
    throw RequestRefused((std::string("'") + name + "' must be a number"));
  };
  read_float(
      "temperature", "must be between 0 and 2",
      [](double v) { return v >= 0.0 && v <= 2.0; },
      [&next](float v) { next.temperature = v; });
  read_number(
      "max_tokens", [&next] { next.max_tokens.reset(); }, "must be positive",
      [](std::int64_t v) { return v > 0; },
      [&next](int v) { next.max_tokens = v; });
  read_float(
      "top_p", "must be above 0 and at most 1",
      [](double v) { return v > 0.0 && v <= 1.0; },
      [&next](float v) { next.top_p = v; });
  read_number(
      "seed", [&next] { next.seed.reset(); }, "",
      [](std::int64_t) { return true; },
      [&next](int v) { next.seed = v; });
  read_number(
      "context_window", [&next] { next.context_window.reset(); }, "must be positive",
      [](std::int64_t v) { return v > 0; },
      [&next](int v) { next.context_window = v; });
  // Dictation, when the reader points it at a server of its own. Only a host is a form field
  // here: the path, model and key are the file's to state, since a path guessed at a typed host
  // is the wrong server's route and a key is not a form's to set. An explicit null or an empty
  // string clears it back to "the host this backend's turns go to", which is what a gateway
  // whose row carries a transcription route wants and what every other row leaves unavailable.
  const std::string dictation = HostFromBody(body, "transcription_host");
  if (json::HasKey(body, "transcription_host")) {
    next.transcription_host =
        dictation.empty() ? std::optional<std::string>{} : std::optional<std::string>(dictation);
    // A dedicated host needs a route that belongs to *it*, and the gateway's row describes the
    // chat product: the OpenAI-compatible transcription server is `/v1/audio/transcriptions`,
    // and no chat row says so. Written with the host so the file never names one without the
    // other, and cleared with it for the same reason. A file that already states a route for a
    // host it is keeping commands an edge case -- a second host on the same page would be a
    // second field -- so this keeps the stored route rather than overwriting it with a guess.
    if (dictation.empty()) {
      next.transcription_path.clear();
    } else if (next.transcription_path.empty()) {
      next.transcription_path = "/v1/audio/transcriptions";
    }
  }
  // The level is a property of the model the way the cap is: which gateway answers decides what
  // "high" puts on the protocol, so it belongs to the choice of model rather than to a session knob.
  // `auto` and an explicit null both mean "no level of our own", which is the state the file
  // spells `default`; the file is where it is written, since the type cannot hold the absence.
  if (json::HasKey(body, "thinking")) {
    const boost::json::value& raw = body.at("thinking");
    if (raw.is_null()) {
      next.thinking = ThinkingLevel::kServerDefault;
    } else if (raw.is_string()) {
      const std::string name = boost::json::value_to<std::string>(raw);
      if (name == "auto" || name == "default" || name.empty()) {
        next.thinking = ThinkingLevel::kServerDefault;
      } else {
        const ThinkingLevel level = ParseThinkingLevel(name);
        // The parser answers with `kServerDefault` for every word it does not know, so that one
        // result stands for a typo as well as for the three spellings handled above: what is
        // left here has to be one of the four real levels or a refusal.
        if (level == ThinkingLevel::kServerDefault) {
          throw RequestRefused("'thinking' must be one of: auto, none, low, medium, high");
        }
        next.thinking = level;
      }
    } else {
      throw RequestRefused("'thinking' must be a string");
    }
  }
  call.runtime.SwitchBackend(next);
  return BackendAsJson(call);
}

// The other servers on this machine, so the page can name a workspace instead of a port. The one
// that answered is not in the list: it is the page's own, and offering a switch to where the
// reader already is is a control that does nothing. The entry carries a label and a port, never a
// directory, so what crosses the protocol is the name a project goes by rather than where it lives.
boost::json::value HandleApiServers(Call&, const boost::json::value&) {
  boost::json::array servers;
  for (const config::ServeRecord& record :
       config::OthersAmong(config::LiveServeRecords(), platform::CurrentProcessId())) {
    servers.push_back(boost::json::object{
        {"name", config::WorkspaceLabel(record.directory)},
        {"port", record.port},
    });
  }
  return servers;
}

boost::json::value HandleApiRewind(Call& call, const boost::json::value& body) {
  const int turn = json::ValueOrDefault<int>(body, "turn", 0);
  if (turn < 1) throw RequestRefused("Missing or invalid 'turn'");
  if (!call.runtime.RewindBefore(static_cast<size_t>(turn))) throw RequestRefused("No such turn");
  return boost::json::object{};
}

// The settings this build knows, with the value in force and where it came from. One shape for
// the whole table, so a page draws a new setting without a new endpoint.
boost::json::array SettingsArray(Runtime& runtime) {
  boost::json::array settings;
  for (const session::SettingView& view : runtime.Settings()) {
    settings.push_back(boost::json::object{
        {"name", view.name},
        {"type", view.type},
        {"value", view.value},
        {"source", view.source},
        {"agent_value", view.agent_value},
    });
  }
  return settings;
}

boost::json::value SettingsBody(Runtime& runtime) {
  return boost::json::object{{"settings", SettingsArray(runtime)}};
}

boost::json::value HandleApiSettings(Call& call, const boost::json::value&) {
  return SettingsBody(call.runtime);
}

boost::json::value HandleApiSetSetting(Call& call, const boost::json::value& body) {
  RequireString(body, "name");
  const std::string name = boost::json::value_to<std::string>(body.at("name"));
  // Absent `value` and an explicit null mean the same thing: clear this override. Only the
  // member being there with something else in it is a value to set.
  const boost::json::value raw =
      json::HasKey(body, "value") ? body.at("value") : boost::json::value();
  call.runtime.SetSetting(name, raw);
  return SettingsBody(call.runtime);
}

boost::json::value HandleApiResetSettings(Call& call, const boost::json::value&) {
  call.runtime.ClearSettings();
  return SettingsBody(call.runtime);
}

// Every route this server answers, with the two things a row cannot leave implicit: who may read
// it, and the shape of what it returns. `key` names the member a listing is filed under, so
// `/api/history` answers `{"messages": [...]}` the way `/api/backend` answers `{"backend": {...}}`:
// one envelope, read from this table, instead of a rule each handler restates.
constexpr Route kRoutes[] = {
    //   target,              method,          handler,              key,          audience,                 status, body
    {"/api/session", http::verb::get, &HandleApiSession, "", Audience::kAnyone, 200, false},
    {"/api/history", http::verb::get, &HandleApiHistory, "messages", Audience::kAnyone, 200, false},
    // The page reads one agent's backend, and writes it back when a choice is made there. Both
    // go through /api/backend: nothing on the page enumerates agents, because there is one.
    //
    // A write has to read its body on both of its rows. The two rows differ only in the envelope
    // -- the first answers under `backend`, the second as a bare object -- but the dispatcher
    // takes the first match, so a first row that did not read the body would hand the handler an
    // empty one and answer "Missing 'gateway'" to every write.
    {"/api/backend", http::verb::get, &HandleApiBackend, "backend", Audience::kAnyone, 200, false},
    {"/api/backend", http::verb::post, &HandleApiSetBackend, "backend", Audience::kAnyone, 200, true},
    {"/api/backend", http::verb::get, &HandleApiBackend, "", Audience::kAnyone, 200, false},
    {"/api/backend", http::verb::post, &HandleApiSetBackend, "", Audience::kAnyone, 200, true},
    {"/api/gateways", http::verb::get, &HandleApiGateways, "", Audience::kAnyone, 200, false},
    {"/api/capabilities", http::verb::get, &HandleApiCapabilities, "", Audience::kAnyone, 200, false},
    {"/api/models", http::verb::get, &HandleApiModels, "", Audience::kAnyone, 200, false},
    {"/api/rewind", http::verb::post, &HandleApiRewind, "", Audience::kAnyone, 200, true},
    {"/api/settings", http::verb::get, &HandleApiSettings, "", Audience::kAnyone, 200, false},
    {"/api/settings", http::verb::post, &HandleApiSetSetting, "", Audience::kAnyone, 200, true},
    {"/api/settings/reset", http::verb::post, &HandleApiResetSettings, "", Audience::kAnyone, 200, false},
    {"/api/servers", http::verb::get, &HandleApiServers, "servers", Audience::kLoopback, 200, false},
};

// The one envelope every route answers in: the handler's payload under the key its row names, or
// the handler's own object when the row names none.
boost::json::value Wrap(std::string_view key, boost::json::value result) {
  if (!key.empty()) {
    return boost::json::object{{std::string(key), std::move(result)}, {"success", true}};
  }
  boost::json::object body = result.is_object() ? std::move(result.as_object())
                                                : boost::json::object{};
  body["success"] = true;
  return body;
}

}  // namespace

bool IsLoopback(const std::string& address) {
  return address.rfind("127.", 0) == 0 || address == "::1" || address == "::ffff:127.0.0.1";
}

Admission Admit(Audience audience, const std::string& address) {
  switch (audience) {
    case Audience::kAnyone:
      return Admission::kAllowed;
    case Audience::kLoopback:
      // An address a socket could not name is not this machine: refusing it is the only answer
      // that keeps the rule true when the caller is unknown.
      return IsLoopback(address) ? Admission::kAllowed : Admission::kNotFromHere;
  }
  return Admission::kAllowed;
}

std::span<const Route> HttpRoutes() { return kRoutes; }

std::string PeerAddress(tcp::socket& socket, beast::error_code& ec) {
  const tcp::endpoint endpoint = socket.remote_endpoint(ec);
  return ec ? std::string{} : endpoint.address().to_string();
}

void DispatchHttpRequest(Runtime& runtime, std::mutex& io_mutex,
                         http::request<http::string_body>&& req,
                         http::response<http::string_body>& res, const std::string& peer,
                         std::uint16_t port) {
  const std::string_view request_target = req.target();
  const std::size_t question = request_target.find('?');
  const std::string_view target = request_target.substr(0, question);
  const std::string_view query =
      question == std::string_view::npos ? std::string_view{} : request_target.substr(question + 1);

  if (IsPageFile(target)) {
    ServeFile(std::string(target), res);
    return;
  }

  // The one address a stored attachment has. Bytes, not JSON: the page puts this in an `img`
  // and the browser does the rest, and the store is the only thing that knows whether the buffer
  // is still there.
  if (target == "/api/attachment") {
    const Admission admission = Admit(Audience::kAnyone, peer);
    if (admission != Admission::kAllowed) {
      SendRefusal(res, admission, target);
      return;
    }
    std::lock_guard<std::mutex> session_lock(io_mutex);
    if (req.method() == http::verb::post) {
      // Writing is last-come-last-served: a page that closed mid-upload leaves bytes nothing
      // refers to, and the payload store's own eviction is what bounds that rather than a
      // reference count this would have to repair.
      StoreAttachment(runtime, req, res);
      return;
    }
    ServeAttachment(runtime, QueryValue(std::string(query), "id"), res);
    return;
  }

  // The one address a recording is handed to. Bytes for the same reason an attachment is, and
  // answered with JSON for a different one: what a reader wants back is the words, and those
  // are a string rather than a file.
  if (target == "/api/transcribe") {
    const Admission admission = Admit(Audience::kAnyone, peer);
    if (admission != Admission::kAllowed) {
      SendRefusal(res, admission, target);
      return;
    }
    if (req.method() != http::verb::post) {
      res.result(http::status::method_not_allowed);
      res.prepare_payload();
      return;
    }
    // The session lock is not taken here on purpose: transcribing is a round trip to another
    // server, and holding the conversation's mutex across it would stop a running turn's
    // frames for as long as the model takes to listen. Nothing in this handler touches the
    // session — it reads the backend and answers with text.
    try {
      TranscribeAudio(runtime, req, res);
    } catch (const std::exception& e) {
      SendError(res, ErrorStatus(e), e.what());
    }
    return;
  }

  for (const Route& route : HttpRoutes()) {
    if (target != route.target || req.method() != route.method) continue;

    const Admission admission = Admit(route.audience, peer);
    if (admission != Admission::kAllowed) {
      SendRefusal(res, admission, route.target);
      return;
    }

    Call call{.query = std::string(query), .runtime = runtime, .address = peer, .loopback = IsLoopback(peer), .port = port};

    try {
      const boost::json::value body = route.has_body ? ParseBody(req) : boost::json::value{};
      std::lock_guard<std::mutex> session_lock(io_mutex);
      SendJson(res, route.status, Wrap(route.key, route.handler(call, body)));
    } catch (const std::exception& e) {
      SendError(res, ErrorStatus(e), e.what());
    }
    return;
  }

  res.result(http::status::not_found);
  res.prepare_payload();
}

}  // namespace pu::serve::detail
