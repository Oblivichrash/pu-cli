// SPDX-License-Identifier: GPL-3.0-only
#pragma once


//
// Turning recorded audio into words.
//
// `Transcribe` is the *protocol* half of dictation -- the multipart upload any transcription
// route reads, and the reading of the words that come back. It lives apart from
// `model_factory.hpp` because which route answers is an endpoint's answer, not a vendor row's:
// an endpoint may name a transcription address and path of its own, and a field a caller can set is
// not a table fact. The vendor's row is still the fallback, so a `llamacpp` endpoint that names
// nothing dials the route its row already states.
//
// Nothing here stores audio and nothing here sends audio to a model as a turn: the recording
// becomes a string, and the string is what reaches the conversation.
//

#include <stdexcept>
#include <string>

#include "pu/model/endpoint.hpp"

namespace pu {
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

// The route exists in the table and no endpoint named one, or the endpoint named none and the
// vendor's row has none either: the product behind this endpoint does not transcribe at all.
class TranscriptionUnavailable : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// The route was reached and refused: a model loaded without an audio projector is the common
// case, and it is a fact about the model rather than a failure of this call.
class TranscriptionRefused : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// `audio` is the bytes as the page recorded them and `media_type` names the container, which
// is what an upload is handed with: a format the container does not state is guessed from an
// extension, so the type decides the spelling too. The transcript comes back as plain text and
// nothing else. Returns an empty string when there is nothing to hear.
std::string Transcribe(const model::Endpoint& cfg, pu::http::HttpClient& http,
                       const std::string& audio, const std::string& media_type,
                       const std::string& language = {});

}  // namespace pu::llm
