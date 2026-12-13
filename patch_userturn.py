import sys


def patch(path, pairs):
    s = open(path).read()
    for old, new in pairs:
        assert s.count(old) == 1, (path, old[:70])
        s = s.replace(old, new)
    open(path, 'w').write(s)
    print('patched', path)


# serve_internal.hpp: the accumulated input audio
patch('src/serve/serve_internal.hpp', [
    ('''  std::string relay_reply_text_;
  std::string relay_call_id_;''',
     '''  std::string relay_reply_text_;
  std::string relay_input_pcm_;
  std::string relay_call_id_;'''),
    ('''  void RelayRecordEvent(const boost::json::value& ev);
  void RelayRecordAssistantReply();''',
     '''  void RelayRecordEvent(const boost::json::value& ev);
  void RelayRecordAssistantReply();
  void RelayCommitUserAudio();'''),
])

# serve_websocket.cpp: the user's spoken turn -- transcribed at commit, shown, recorded
patch('src/serve/serve_websocket.cpp', [
    ('''#include "pu/llm/speech.hpp"
#include "pu/llm/transcribe.hpp"''',
     '''#include "pu/llm/speech.hpp"
#include "pu/llm/transcribe.hpp"

#include <cmath>'''),
    ('''void WebSocketConnection::StartRelay(http::request<http::string_body> req) {''',
     '''std::string Base64Decode(std::string_view text) {
  static const std::string digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  int acc = 0;
  int bits = 0;
  for (const char c : text) {
    if (c == '=' || c == '\\n' || c == '\\r') continue;
    const auto pos = digits.find(c);
    if (pos == std::string::npos) continue;
    acc = (acc << 6) | static_cast<int>(pos);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<char>((acc >> bits) & 0xFF));
    }
  }
  return out;
}

std::string WavFor(const std::string& pcm, int rate) {
  const std::size_t data_size = pcm.size();
  const std::uint32_t byte_rate = static_cast<std::uint32_t>(rate) * 2u;
  std::string wav;
  wav.reserve(44 + data_size);
  wav += "RIFF";
  {
    const std::uint32_t v = static_cast<std::uint32_t>(36 + data_size);
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  wav += "WAVEfmt ";
  {
    const std::uint32_t v = 16;
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  {
    const std::uint16_t fmt = 1, ch = 1;
    wav.append(reinterpret_cast<const char*>(&fmt), 2);
    wav.append(reinterpret_cast<const char*>(&ch), 2);
    wav.append(reinterpret_cast<const char*>(&rate), 4);
    wav.append(reinterpret_cast<const char*>(&byte_rate), 4);
    const std::uint16_t align = 2, bits = 16;
    wav.append(reinterpret_cast<const char*>(&align), 2);
    wav.append(reinterpret_cast<const char*>(&bits), 2);
  }
  wav += "data";
  {
    const std::uint32_t v = static_cast<std::uint32_t>(data_size);
    wav.append(reinterpret_cast<const char*>(&v), 4);
  }
  wav += pcm;
  return wav;
}

void WebSocketConnection::StartRelay(http::request<http::string_body> req) {'''),
])

print('user-turn helpers done')
