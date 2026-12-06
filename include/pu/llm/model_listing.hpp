// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "pu/core/http_client.hpp"
#include "pu/model/listing.hpp"

namespace pu {

namespace model {
struct Endpoint;
}

}  // namespace pu

namespace pu::llm {

// The catalogue is on the chat base's origin, not under it: appending /v3/config to
// the chat base is answered 404.
inline std::string TencentCatalogUrl(const std::string& address) {
  constexpr std::string_view kVersionSegment = "/v2";
  std::string origin = address;
  if (origin.ends_with(kVersionSegment)) {
    origin.resize(origin.size() - kVersionSegment.size());
  }
  return origin + "/v3/config";
}

}  // namespace pu::llm

namespace pu {

class LLMProvider;

// How a vendor's catalogue is fetched once its origin is known: where the listing lives, and
// the shape its answer is read with. Exposed so a probe can fetch the same endpoint the lister
// does and diff the bytes against the same names, rather than restating either.
struct ListingTarget {
  std::string url;
  model::CatalogShape shape;
};

class ModelLister {
 public:
  virtual ~ModelLister() = default;

  virtual std::vector<model::ModelEntry> ListModels(const std::string& address,
                                                  const std::string& api_key,
                                                  http::HttpClient& http) const = 0;

  // The target this lister would read for `address`, or nothing for a lister that has no
  // catalogue to describe. A probe asks the lister rather than matching on a vendor's name,
  // so a vendor added with its own catalogue is probed the moment it is listed.
  virtual std::optional<model::ListingTarget> Target(const std::string& /*address*/) const {
    return std::nullopt;
  }
};

}  // namespace pu

// How much of a listing to print. `kIds` is the default and answers "what can I pick"; `kCaps`
// adds the columns that decide between two models that both work, which is the question a
// listing is consulted for after the first one. It is a parameter rather than a second
// renderer so the two answers cannot disagree about a model's price or its active marker.
namespace pu::llm {

enum class ListingDetail { kIds, kCaps };

// Renders a listing as both the `models` command and the `/models` command print it. An
// empty listing says so rather than printing a heading over nothing.
std::string FormatModelList(const std::vector<model::ModelEntry>& models,
                            std::string_view vendor,
                            std::string_view address,
                            std::string_view active_model,
                            ListingDetail detail = ListingDetail::kIds);

// What a catalogue says about one model, as a line: `tools images max-in=128000`. Empty when it
// said nothing. Exported because the setup wizard asks the same question of the same catalogue
// and a reader deciding between two models should get the same words wherever they are asked
// -- a second rendering would be a second vocabulary.
std::string CapabilityLine(const model::Capabilities& caps);

class OllamaModelLister final : public pu::ModelLister {
 public:
  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;
};

class OpenAIModelLister final : public pu::ModelLister {
 public:
  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;
};

// Read from `{origin}/v3/config`; `/models` is not a route there. The headers are the
// vendor's, which is why they are handed in rather than named here.
class TencentModelLister final : public pu::ModelLister {
 public:
  explicit TencentModelLister(std::vector<std::string> headers = {});

  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;

 private:
  std::vector<std::string> headers_;
};

// The catalogue answers the OpenAI shape, but the request carries `x-api-key` and the version
// header rather than a bearer, so the key is handed in as a header like Tencent's are.
class AnthropicModelLister final : public pu::ModelLister {
 public:
  std::vector<model::ModelEntry> ListModels(const std::string& address, const std::string& api_key,
                                          http::HttpClient& http) const override;

  std::optional<model::ListingTarget> Target(const std::string& address) const override;
};

// The target an endpoint's own lister would read, taken from the vendor table rather than from
// the vendor's name: a product that brings its own catalogue is probed through the same
// declaration that lists it. Nothing comes back when the table names no lister for it.
std::optional<model::ListingTarget> ListingTargetForVendor(const model::Endpoint& endpoint);

// One catalogue read through a schema the caller brings: what a probe or a test asks a
// candidate catalogue with, before the vendor's row declares it.
std::vector<model::ModelEntry> ReadCatalogue(const std::string& url, const std::string& api_key,
                                             const std::vector<std::string>& headers,
                                             http::HttpClient& http, const model::CatalogShape& shape);

// The keys a catalogue's model objects carry that its shape reads nowhere, each with the number
// of models naming it: what the vendor added that this build has not met. Empty when the
// projection is complete.
std::vector<std::string> UnreadCatalogueKeys(const model::Endpoint& endpoint,
                                             const std::vector<model::ModelEntry>& models);

}  // namespace pu::llm
