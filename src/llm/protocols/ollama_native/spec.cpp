// SPDX-License-Identifier: GPL-3.0-only
#include "pu/llm/protocol_spec.hpp"

#include "llm/protocols/ollama_native/provider.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace pu::llm {
namespace {

constexpr std::string_view kContainers[] = {"message"};

constexpr ReplyShape kReply{.containers = kContainers};

std::unique_ptr<pu::LLMProvider> MakeProvider(const model::ModelBinding& cfg,
                                              std::shared_ptr<pu::http::HttpClient> http) {
  OllamaNativeProvider::Config protocol;
  FillProtocolConfig(protocol, cfg);
  protocol.seed = cfg.seed;
  return std::make_unique<OllamaNativeProvider>(std::move(protocol), std::move(http));
}

std::unique_ptr<pu::llm::ModelLister> MakeListing() { return std::make_unique<OllamaNativeModelLister>(); }

std::vector<std::string> NoListingHeaders() { return {}; }

std::string ProbeBody(const model::ModelBinding& cfg, std::string_view prompt) {
  return ProbeBodyJson({
      {"model", cfg.model},
      {"stream", true},
      {"messages", ProbeMessages(prompt)},
  });
}

}  // namespace

const ProtocolSpec& OllamaNativeSpec() {
  static const ProtocolSpec shape{
      .protocol = model::Protocol::kOllamaNative,
      .name = "ollama-native",
      .endpoint_path = "/api/chat",
      .attachments = model::AttachmentFormat::kOllamaNativeImages,
      .capabilities = {true, true, true, false, false, true, true, false},
      .reply = kReply,
      .probe_body = &ProbeBody,
      .make_provider = &MakeProvider,
      .make_listing = &MakeListing,
      .listing_headers = &NoListingHeaders,
  };
  return shape;
}

}  // namespace pu::llm
