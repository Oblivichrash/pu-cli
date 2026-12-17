// SPDX-License-Identifier: GPL-3.0-only
#include "products/product_support.hpp"

#include <array>

namespace pu::products {
namespace {

const std::array<model::RouteSpec, 2> kRoutes = {{
    {
        .protocol = model::Protocol::kChatCompletions,
        .default_address = "https://api.openai.com/v1",
        .make_listing = ProtocolSpecFor(model::Protocol::kChatCompletions).make_listing,
        .listing_headers = ProtocolSpecFor(model::Protocol::kChatCompletions).listing_headers,
        .transcription_path = {},
        .attachments = ProtocolSpecFor(model::Protocol::kChatCompletions).attachments,
        .keys = kLevelKey,
        .effort_names = CloudEfforts,
    },
    {
        .protocol = model::Protocol::kResponses,
        .default_address = "https://api.openai.com/v1",
        .make_listing = ProtocolSpecFor(model::Protocol::kResponses).make_listing,
        .listing_headers = ProtocolSpecFor(model::Protocol::kResponses).listing_headers,
        .transcription_path = {},
        .attachments = ProtocolSpecFor(model::Protocol::kResponses).attachments,
        .keys = kLevelKey,
        .effort_names = CloudEfforts,
    },
}};

const std::array<model::Product, 1> kProduct = {{
    model::Product{
        .id = model::ProductId::kOpenAI,
        .name = "openai",
        .api_key_env = "OPENAI_API_KEY",
        .routes = kRoutes,
    },
}};

}  // namespace

std::span<const model::Product> OpenAIRows() { return kProduct; }

}  // namespace pu::products
