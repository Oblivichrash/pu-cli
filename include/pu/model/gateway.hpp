// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pu/model/listing.hpp"

namespace pu {

class LLMProvider;
class ModelLister;

namespace http {
class HttpClient;
}

}  // namespace pu

namespace pu::model {

struct Backend;

enum class GatewayId {
  kOllama,
  kOllamaCloud,
  kOpenAI,
  kDeepSeek,
  kNim,
  kTencent,
  kTencentMessages,
  kAnthropic,
  kLlamaCpp,
  kOpenAIResponses,
};

std::string DefaultHostFor(GatewayId id);

enum class WireProtocol {
  kOpenAI,
  kOllama,
  kAnthropic,
  kResponses,
  kCount,
};

inline constexpr int kWireProtocolCount = static_cast<int>(WireProtocol::kCount);

std::string_view GatewayEndpointPath(GatewayId id);

std::string_view GatewayTranscriptionPath(GatewayId id);

const char* GatewayName(GatewayId id);
std::string GatewayNames();

std::optional<GatewayId> ParseGatewayId(std::string_view name);

std::string_view ApiKeyEnvFor(GatewayId id);

std::optional<std::string> ApiKeyFromEnvironment(GatewayId id);

bool GatewayKeyRequired(GatewayId id);

enum class BillingKind {
  kNone,
  kReported,
};

struct Billing {
  BillingKind kind = BillingKind::kNone;
  std::string_view field;
  std::string_view unit;
};

enum class AttachmentWire {
  kNone,
  kOpenAIContentBlocks,
  kAnthropicBlocks,
  kOllamaImages,
};

AttachmentWire GatewayAttachments(GatewayId id);

std::string GatewaysTakingFiles();

struct Gateway {
  GatewayId id;
  std::string_view name;
  std::string_view default_host;
  std::string_view api_key_env;
  bool key_required = true;
  WireProtocol protocol;
  std::string_view endpoint_path;
  std::string (*make_probe_body)(const Backend&, std::string_view prompt);
  std::unique_ptr<pu::LLMProvider> (*make_provider)(const Backend&,
                                                    std::shared_ptr<pu::http::HttpClient>);
  std::unique_ptr<pu::ModelLister> (*make_listing)();
  std::vector<std::string> (*listing_headers)();
  Billing billing{};
  bool prefixes_agent_name = false;
  std::string_view transcription_path;
  AttachmentWire attachments = AttachmentWire::kNone;
};

void InstallGatewayTable();

std::span<const Gateway> Gateways();

const Gateway* FindGateway(std::string_view name);

const Gateway& GatewayForId(GatewayId id);

}  // namespace pu::model
