// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <memory>
#include <string>

#include <boost/json.hpp>

#include "pu/core/http_client.hpp"
#include "tools/tool.hpp"

namespace pu::tools {

// Web search through the product's search endpoint, the same shape as the voice input
// (speech/transcribe) path: a base address plus a Bearer key from the environment.
// Results are cleaned and rendered as Markdown for the model to read. The tool name the
// model sees is `web_search` (no suffix).
class WebSearchTool : public pu::Tool {
 public:
  WebSearchTool(std::string address, std::string path, std::string api_key,
                std::shared_ptr<pu::http::HttpClient> http);

  std::string Name() const override;
  std::string Description() const override;
  boost::json::value ParametersSchema() const override;
  std::string Execute(const boost::json::value& args, pu::ToolContext& ctx) override;

 private:
  std::string address_;
  std::string path_;
  std::string api_key_;
  std::shared_ptr<pu::http::HttpClient> http_;
};

}  // namespace pu::tools
