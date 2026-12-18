// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "pu/products/model_binding.hpp"

namespace pu::llm {

struct FieldCapture {
  std::string product;
  std::string address;
  std::string model;

  unsigned http_status = 0;
  size_t bytes = 0;
  size_t frames = 0;
  bool stream_parsed = false;

  std::map<std::string, std::set<std::string>> keys;

  std::string error;

  bool Succeeded() const { return stream_parsed; }
};

FieldCapture CaptureFields(const products::ModelBinding& endpoint, pu::http::HttpClient& http,
                        const std::string& prompt, const std::optional<std::string>& raw_path);

std::string FormatFieldCapture(const FieldCapture& report);

struct ListingReport {
  std::string product;
  std::string url;
  unsigned http_status = 0;
  size_t bytes = 0;
  size_t entries = 0;
  bool parsed = false;

  std::map<std::string, std::set<std::string>> keys;

  std::vector<std::string> shape_fields_absent;

  std::string error;

  bool Succeeded() const { return parsed; }
};

ListingReport ProbeListing(const products::ModelBinding& endpoint, pu::http::HttpClient& http);

std::string FormatListingReport(const ListingReport& report);

}  // namespace pu::llm
