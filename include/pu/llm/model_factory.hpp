// SPDX-License-Identifier: GPL-3.0-only
#pragma once

//
// Turning an endpoint into something that reaches a network.
//
// `Endpoint` is a description, and a description does not dial. These two functions do, which is
// why they live in `llm` rather than beside the structure: one builds the provider a turn goes
// through, the other reads the catalogue the provider's address publishes. Keeping them apart lets
// `model` be included by code that only formats a table, without that code pulling in a
// provider or an HTTP client.
//
// Dictation is the third such reach and lives in `transcribe.hpp`: it is a different question
// (a recording, not a turn) with a different failure and its own route, and a caller that only
// builds providers should not have to include it.
//

#include <memory>
#include <string>
#include <vector>

#include "pu/model/endpoint.hpp"
#include "pu/model/listing.hpp"

namespace pu {
class LLMProvider;
namespace http {
class HttpClient;
}  // namespace http
}  // namespace pu

namespace pu::llm {

// The provider an endpoint names: which product it is decides which one is built, and the address
// and key it carries are what that provider dials.
std::unique_ptr<pu::LLMProvider> CreateEndpoint(const model::Endpoint& cfg,
                                               std::shared_ptr<pu::http::HttpClient> http);

// Reads the model listing the endpoint's address reports, with what the address says about each
// model. The vendor answers where that listing lives. A listing that names no model is an
// empty vector, not an error. Throws HttpError on a failed read.
std::vector<model::ModelEntry> ListModels(const model::Endpoint& cfg, pu::http::HttpClient& http);
// The same read through a schema the caller brings: what a probe or a test asks a candidate
// catalogue with, before the vendor's row declares it.
std::vector<model::ModelEntry> ListModels(const model::Endpoint& cfg, pu::http::HttpClient& http,
                                          const model::CatalogShape& shape);

}  // namespace pu::llm
