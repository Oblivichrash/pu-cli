// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/transcribe.hpp"

#include "pu/core/http_client.hpp"
#include "pu/core/json.hpp"
#include "pu/core/text.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pu::llm {
namespace {

// The extension a container is named by, which is part of the upload rather than decoration:
// the receiving decoder is handed a filename and picks its reader from it when the bytes do
// not settle the question themselves. A type nothing here knows falls back to the part's own
// extension-less spelling rather than to a guess that would teach the decoder the wrong thing.
std::string ExtensionFor(std::string_view media_type) {
  if (media_type.ends_with("/wav") || media_type.ends_with("/x-wav") ||
      media_type.ends_with("/wave")) {
    return ".wav";
  }
  if (media_type.ends_with("/mpeg") || media_type.ends_with("/mp3")) return ".mp3";
  if (media_type.ends_with("/flac") || media_type.ends_with("/x-flac")) return ".flac";
  if (media_type.ends_with("/ogg")) return ".ogg";
  if (media_type.ends_with("/webm")) return ".webm";
  return {};
}

// One upload, in the multipart form every transcription route reads: a single `file` part
// carrying the recording under a name that says what it is. The text fields a caller may add
// ride in the same body, so the whole request is one upload rather than an upload beside a
// query string a server would have to be told to read.
std::string Multipart(std::string_view audio, std::string_view filename,
                      std::string_view media_type, const std::string& model,
                      const std::string& language) {
  // A fixed boundary rather than a random one: the payload is audio, and a byte run this long
  // appearing inside a recording by chance is not a thing that happens. A random boundary
  // would mean the body could not be compared against a recording of it in a test.
  constexpr std::string_view kBoundary = "pu-transcribe-boundary";

  std::string body;
  const auto field = [&](std::string_view name, const std::string& value) {
    if (value.empty()) return;
    body += "--" + std::string(kBoundary) + "\r\n";
    body += "Content-Disposition: form-data; name=\"" + std::string(name) + "\"\r\n\r\n";
    body += value + "\r\n";
  };
  field("model", model);
  field("language", language);

  body += "--" + std::string(kBoundary) + "\r\n";
  body += "Content-Disposition: form-data; name=\"file\"; filename=\"" + std::string(filename) +
          "\"\r\n";
  body += "Content-Type: " + std::string(media_type) + "\r\n\r\n";
  body.append(audio);
  body += "\r\n--" + std::string(kBoundary) + "--\r\n";
  return body;
}

// The words a transcription answer holds. The finished form is what a request without
// `stream` is answered with, and the streamed events each carry a piece of the same text, so
// a server that answers either is read the same way: every `text` it names, joined.
std::string ReadTranscript(const std::string& body) {
  const std::optional<boost::json::value> parsed = json::TryParse(body);
  if (!parsed) return {};
  const boost::json::object* top = parsed->if_object();
  if (top == nullptr) return {};

  // `{"text": "..."}` and `{"transcript": "..."}` are the two spellings in use; whichever is
  // there is the whole answer, and reading both keeps this from depending on which product
  // wrote its server against which draft of the API.
  for (const char* key : {"text", "transcript"}) {
    const auto found = top->find(key);
    if (found != top->end() && found->value().is_string()) {
      return std::string(found->value().as_string());
    }
  }
  return {};
}

}  // namespace

std::string Transcribe(const model::Endpoint& cfg, pu::http::HttpClient& http,
                       const std::string& audio, const std::string& media_type,
                       const std::string& language) {
  // The route is a fact about the product, but the address may be a second one: an endpoint that
  // names a transcription address is sent there, and one that names none transcribes on the address
  // its turns go to. `route` is the path that address answers, empty where it offers none.
  const bool dedicated = cfg.transcription_address.has_value();
  const std::string address = cfg.TranscriptionHost();

  // The path, from the endpoint when it states one, else from the vendor's row. A dedicated
  // address is a *different server*, so the table's row -- which describes the chat product, not
  // that server -- is the wrong source for its path: an OpenAI-compatible transcription server
  // is `/v1/audio/transcriptions` and a table row for the chat product would never say so.
  std::string_view route = cfg.transcription_path;
  if (route.empty() && !dedicated) route = model::VendorTranscriptionPath(cfg.vendor);
  if (route.empty()) {
    throw TranscriptionUnavailable("the vendor " + std::string(model::VendorName(cfg.vendor)) +
                                   " has no transcription route");
  }
  if (audio.empty()) return {};

  // The uploaded name is derived from the type the page stated, so the decoder is handed both
  // a container and a spelling of it. A model is named only when the endpoint has one: an empty
  // `model` field is a field a server validates against its catalogue, and sending one would
  // turn "the loaded model" into "a model named nothing".
  const std::string model = cfg.transcription_model.value_or(cfg.model);
  const std::string filename = "audio" + ExtensionFor(media_type);
  const std::string body = Multipart(audio, filename, media_type, model, language);

  std::vector<std::string> headers{
      "Content-Type: multipart/form-data; boundary=pu-transcribe-boundary",
  };
  const std::string key = cfg.transcription_api_key.value_or(cfg.api_key.value_or(""));
  if (const std::string bearer = http::BearerHeader(key); !bearer.empty()) {
    headers.push_back(bearer);
  }

  std::string answer;
  const unsigned status =
      http.PostStream(address + std::string(route), body, headers,
                      [&answer](char* data, size_t total) -> size_t {
                        answer.append(data, total);
                        return total;
                      },
                      nullptr);

  if (status == 501) {
    // The route exists and the model behind it hears nothing: a model loaded without an audio
    // projector. The server says so itself, and repeating its words is more use than a code.
    throw TranscriptionRefused(
        answer.empty() ? std::string("the server has no audio model loaded")
                       : std::string(text::Trim(std::string_view(answer))));
  }
  if (status < 200 || status >= 300) {
    const std::string reason =
        answer.empty() ? "the server answered " + std::to_string(status) : answer;
    throw TranscriptionRefused(std::string(text::Trim(std::string_view(reason))));
  }

  const std::string transcript = ReadTranscript(answer);
  // A refusal arrives as text in some servers and as a JSON error in others; a 200 that names
  // no words is neither a transcript nor a transport failure, so it is reported as the empty
  // answer it is rather than passed on as speech nobody said.
  return std::string(text::Trim(std::string_view(transcript)));
}

}  // namespace pu::llm
