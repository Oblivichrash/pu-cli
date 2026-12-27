// SPDX-License-Identifier: GPL-3.0-only
#include "pu/config/error.hpp"
#include "pu/core/cancellation.hpp"
#include "core/error.hpp"
#include <system_error>
#include "pu/runtime/runtime.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <ranges>
#include <system_error>
#include <variant>

#include <boost/json.hpp>
#include <spdlog/spdlog.h>
#include "pu/core/json.hpp"
#include "core/workspace_path.hpp"

#include "config/agent_reader.hpp"
#include "config/agent_setup.hpp"
#include "pu/config/agents.hpp"
#include "pu/products/product.hpp"
#include "pu/products/route_adapter.hpp"
#include "tools/ask_dir_tool.hpp"
#include "tools/edit.hpp"
#include "tools/read_file.hpp"
#include "tools/voice_tool.hpp"
#include "tools/web_search.hpp"
#include "core/logging.hpp"
#include "core/text.hpp"

#include "core/beast_http_client.hpp"
#include "core/platform.hpp"
#include "pu/session/session.hpp"
#include "pu/llm/model_factory.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "mcp/client.hpp"
#include "tools/bash.hpp"
#include "tools/paging.hpp"
#include "tools/tool.hpp"
#include "tools/toolbox.hpp"
#include "runtime/mcp_tool.hpp"

namespace pu {

struct Runtime::Impl {
  bool is_initialized = false;
  std::unique_ptr<AgentManager> agent_manager;
  std::unique_ptr<CommandRouter> command_router;
  std::shared_ptr<pu::http::HttpClient> http_client;
  Toolbox toolbox;
  std::unique_ptr<Executor> executor;
  tools::Pager pager;
  std::filesystem::path workspace_root;

  bool delegated = false;
  bool ephemeral = false;
  CancellationToken turn_cancel;
  std::chrono::steady_clock::time_point turn_deadline{};  // zero: no deadline
  std::shared_ptr<Session> current_session;
  mutable std::mutex overrides_mutex;

  std::string default_agent_override;
  std::string config_path;
  Runtime::Options options;

  std::vector<std::shared_ptr<mcp::McpClient>> mcp_clients;

  mutable std::mutex profile_mutex;
  mutable std::optional<products::ModelProfile> profile;
  mutable std::string profile_key;
};

namespace {

void BackupUnreadableSession(const std::filesystem::path& path, const std::string& reason) {
  std::error_code ec;
  auto backup_path = path;
  backup_path += ".bak";

  std::filesystem::remove(backup_path, ec);
  std::error_code rename_ec;
  std::filesystem::rename(path, backup_path, rename_ec);
  if (rename_ec) {
    std::filesystem::remove(path, ec);
    spdlog::error("failed to back up session.json: {}", rename_ec.message());
  }

  spdlog::error(
      "session.json cannot be loaded by this build, so it is discarded and a fresh conversation starts.\n"
      "  file:    {}\n"
      "  backup:  {}\n"
      "  reason:  {}",
      path.string(), backup_path.string(), reason);
}

std::shared_ptr<Session> LoadSessionFromFile(const std::filesystem::path& path) {
  if (!std::filesystem::exists(path)) return nullptr;

  boost::json::value j;
  {
    std::ifstream file(path);
    if (!file.is_open()) return nullptr;

    try {
      file >> j;
    } catch (const std::exception& e) {
      BackupUnreadableSession(path, std::string("body does not parse: ") + e.what());
      return nullptr;
    }
  }

  auto session = Session::Deserialize(j);
  if (session) return session;

  std::string reason;
  if (!json::HasKey(j, "schema_version")) {
    reason = "missing schema_version";
  } else if (const int version = json::ValueOrDefault<int>(j, "schema_version", 0);
             version != kSessionSchemaVersion) {
    reason = "schema_version " + std::to_string(version) + ", this build reads " +
             std::to_string(kSessionSchemaVersion);
  } else {
    reason = "history is not node storage";
  }
  BackupUnreadableSession(path, reason);
  return nullptr;
}

std::size_t HighestRankIn(const Session& session) {
  std::size_t highest = 0;
  for (const session::MessageNode* node : session.Messages().Chain()) {
    const auto* receipt = std::get_if<session::ToolPayload>(&node->payload);
    if (receipt == nullptr || !receipt->origin) continue;
    highest = std::max(highest, receipt->origin->rank);
  }
  return highest;
}

}  // namespace

Runtime::Runtime() : impl_(std::make_unique<Impl>()) {}

Runtime::Runtime(Options options) : impl_(std::make_unique<Impl>()) {
  impl_->options = std::move(options);
  impl_->workspace_root = impl_->options.workspace_root;
  impl_->ephemeral = impl_->options.ephemeral;
  impl_->delegated = impl_->options.delegated;
  impl_->default_agent_override = impl_->options.default_agent;
  impl_->turn_cancel = impl_->options.cancel_token;
  impl_->turn_deadline = impl_->options.deadline;
  impl_->config_path = impl_->options.config_path;
}

Runtime::~Runtime() = default;

void Runtime::SetWorkspaceRoot(std::filesystem::path root) {
  impl_->workspace_root = std::move(root);
}

void Runtime::SetEphemeral(bool ephemeral) { impl_->ephemeral = ephemeral; }

std::filesystem::path Runtime::WorkspaceRoot() const { return impl_->workspace_root; }
const std::string& Runtime::ConfigPath() const { return impl_->config_path; }

void Runtime::Initialize(const std::string& config_path) {
  if (impl_->is_initialized) return;

  if (impl_->workspace_root.empty()) impl_->workspace_root = std::filesystem::current_path();

  pu::SetWorkspaceRoot(impl_->workspace_root);

  if (!pu::IsLoggingInitialized()) {
    std::string log_level = std::getenv("PU_LOG_LEVEL") ? std::getenv("PU_LOG_LEVEL") : "";
    pu::InitLogging(log_level);
  }

  std::string cfg_path = config_path.empty() ? impl_->options.config_path : config_path;
  if (cfg_path.empty()) {
    cfg_path = (impl_->workspace_root / ".pu" / "agents.json").string();
  }

  const char* explicit_config = std::getenv("PU_AGENTS_CONFIG");
  if (explicit_config && *explicit_config) {
    if (!std::filesystem::exists(explicit_config)) {
      throw std::system_error{config::errc::invalid_config, std::string("PU_AGENTS_CONFIG points at a missing file: ") + explicit_config};
    }
    cfg_path = explicit_config;
  } else if (!std::filesystem::exists(cfg_path)) {
    cfg_path = config::FindConfigPath();
  }
  if (cfg_path.empty()) {
    throw std::system_error{config::errc::invalid_config, "Configuration file not found. Place agents.json in ./.pu/ or ~/.pu/."};
  }

  impl_->config_path = cfg_path;

  auto agents_cfg = config::LoadAgentConfig(cfg_path);

  // A delegated Runtime is the child's own boundary answering: its file decides whether it
  // can be called at all, and silence is no.
  if (impl_->delegated && agents_cfg.delegation != "open") {
    throw std::system_error{
        config::errc::invalid_config,
        "the agent at '" + cfg_path + "' does not accept delegation (delegation: " +
            agents_cfg.delegation + ")"};
  }

  if (!impl_->default_agent_override.empty() && agents_cfg.name != impl_->default_agent_override) {
    throw std::system_error{config::errc::invalid_config, "configuration at " + cfg_path + " describes '" + agents_cfg.name +
                       "', not requested agent '" + impl_->default_agent_override + "'"};
  }

  const std::string& active_agent = agents_cfg.name;

  impl_->agent_manager = std::make_unique<AgentManager>();
  impl_->agent_manager->SetActiveAgent(active_agent);
  impl_->agent_manager->LoadAgentConfigs({agents_cfg});

  impl_->command_router = std::make_unique<CommandRouter>(*this);

  impl_->executor = std::make_unique<Executor>();
  impl_->executor->SetDelegate([this](const Delegation& request) {
    return Delegate(request);
  });
  impl_->executor->SetStopCheck([this] { return StopRequested(); });
  impl_->http_client = std::make_shared<pu::http::BeastHttpClient>();

  RebuildToolbox(agents_cfg);

  const auto session_path = impl_->workspace_root / ".pu" / "session.json";
  if (!impl_->ephemeral && std::filesystem::exists(session_path)) {
    impl_->current_session = LoadSessionFromFile(session_path);
    if (impl_->current_session != nullptr) impl_->pager.ContinueRankingFrom(HighestRankIn(*impl_->current_session));
  }
  DefaultSession();

  if (impl_->current_session) {
    auto& spec = impl_->current_session->Spec();
    if (spec.agent_name != active_agent) {
      spdlog::warn("Session names an agent that is not configured: {}; using {}", spec.agent_name,
                   active_agent);
      spec.agent_name = active_agent;
    }
  }

  impl_->is_initialized = true;
}

void Runtime::Shutdown() {
  SaveCurrentSession();
  mcp::DisconnectMcpServers(impl_->mcp_clients);
  FlushLogging();
  pu::SetWorkspaceRoot({});
}

std::vector<std::string> Runtime::ToolNames() const { return impl_->toolbox.ToolNames(); }

std::vector<Runtime::ToolView> Runtime::ToolViews() const {
  std::vector<ToolView> views;
  for (const Tool* tool : impl_->toolbox.Tools()) {
    views.push_back({tool->Name(), tool->Description(), tool->ParametersSchema()});
  }
  return views;
}

std::string Runtime::ExecuteTool(const std::string& name, const boost::json::value& args,
                                 ToolContext& ctx) {
  return impl_->toolbox.ExecuteTool(name, args, ctx);
}

std::optional<Runtime::PayloadView> Runtime::FindPayload(std::string_view id) const {
  const auto buffer = impl_->pager.FindPayload(id);
  if (buffer == nullptr) return std::nullopt;
  return PayloadView{buffer->media_type(), buffer->name(), buffer->payload()};
}

std::string Runtime::AttachPayload(std::string bytes, std::string media_type, std::string name) {
  const auto stored = impl_->pager.Attach(bytes, std::move(media_type), std::move(name));
  return stored == nullptr ? std::string{} : stored->id();
}

std::size_t Runtime::PayloadBound(std::string_view media_type) const {
  return impl_->pager.PayloadBound(media_type);
}

void Runtime::EnableApprovalGate() { impl_->executor->EnableApprovalGate(); }
void Runtime::SetOnApprovalAsk(std::function<void(const std::string&)> cb) {
  impl_->executor->SetOnApprovalAsk(std::move(cb));
}
void Runtime::ResolveApproval(bool allow, std::string note) {
  impl_->executor->ResolveApproval(allow, std::move(note));
}
void Runtime::AbandonApproval() { impl_->executor->AbandonApproval(); }

AgentManager& Runtime::Agents() { return *impl_->agent_manager; }
const AgentManager& Runtime::Agents() const { return *impl_->agent_manager; }
pu::http::HttpClient& Runtime::Http() { return *impl_->http_client; }
std::shared_ptr<pu::http::HttpClient> Runtime::SharedHttp() { return impl_->http_client; }

void Runtime::SaveCurrentSession() {
  if (!impl_->current_session || impl_->ephemeral) return;
  if (impl_->current_session->Messages().Graph().Size() == 0) return;
  auto path = impl_->workspace_root / ".pu" / "session.json";
  std::filesystem::create_directories(path.parent_path());
  std::ofstream file(path);
  if (file.is_open()) {
    auto j = impl_->current_session->Serialize();
    file << json::PrettyPrint(j);
  } else {
    spdlog::warn("Failed to write session file: {}", path.string());
  }
}

bool Runtime::RewindBefore(size_t turn) {
  if (!DefaultSession()->Messages().RewindBefore(turn)) return false;
  DefaultSession()->ContinuationState() = {};
  SaveCurrentSession();
  return true;
}

const config::SecurityPolicy* Runtime::SecurityPolicy() const {
  return impl_->executor->SecurityPolicy();
}

std::shared_ptr<Session> Runtime::DefaultSession() {
  if (impl_->current_session) return impl_->current_session;

  auto session = std::make_shared<Session>();
  session->SetAgent(impl_->agent_manager->ActiveAgentName());

  impl_->current_session = session;
  return impl_->current_session;
}

const config::AgentEntry& Runtime::ActiveAgent() const {
  return *impl_->agent_manager->AgentConfig(impl_->agent_manager->ActiveAgentName());
}

products::ModelBinding Runtime::ConfiguredModelBinding() const {
  return ActiveAgent().model_binding;
}

products::ModelBinding Runtime::CurrentModelBinding() const {
  const products::ModelBinding endpoint = ConfiguredModelBinding();
  if (!impl_->current_session) return endpoint;
  return session::InForce::Resolve(endpoint, Overrides()).model_binding;
}

const config::TranscriptionConfig& Runtime::CurrentTranscription() const {
  return ActiveAgent().transcription;
}

config::TranscriptionPatch Runtime::CurrentTranscriptionPatch() const {
  return config::ReadTranscriptionPatch(impl_->config_path, impl_->agent_manager->ActiveAgentName());
}

const config::WebSearchConfig& Runtime::CurrentWebSearch() const {
  return ActiveAgent().web_search;
}

config::WebSearchPatch Runtime::CurrentWebSearchPatch() const {
  return config::ReadWebSearchPatch(impl_->config_path, impl_->agent_manager->ActiveAgentName());
}

void Runtime::SetWebSearch(const config::WebSearchPatch& patch) {
  config::UpdateAgentWebSearch(impl_->config_path, patch);
  const std::string active = impl_->agent_manager->ActiveAgentName();
  std::vector<config::AgentEntry> entries;
  for (const auto& name : impl_->agent_manager->AgentNames()) {
    const config::AgentEntry* entry = impl_->agent_manager->AgentConfig(name);
    if (name == active) {
      config::AgentEntry switched = config::LoadAgentConfig(impl_->config_path);
      entries.push_back(std::move(switched));
    } else {
      entries.push_back(*entry);
    }
  }
  impl_->agent_manager->LoadAgentConfigs(entries);
}

std::optional<products::ReasoningEffort> Runtime::CurrentReasoningEffort() const {
  return CurrentModelBinding().reasoning.effort;
}

std::optional<int> Runtime::CurrentReasoningBudget() const {
  return CurrentModelBinding().reasoning.budget_tokens;
}

const products::ModelProfile& Runtime::CurrentProfile() const {
  const products::ModelBinding endpoint = CurrentModelBinding();
  const std::string key = std::string(products::ProductName(endpoint.product)) + "\x1f" +
                          std::string(products::ProtocolName(endpoint.protocol)) + "\x1f" +
                          endpoint.address + "\x1f" + endpoint.model;
  std::lock_guard<std::mutex> lock(impl_->profile_mutex);
  if (impl_->profile.has_value() && impl_->profile_key == key) return *impl_->profile;

  products::ModelProfile read;
  try {
    for (const products::ModelEntry& entry : llm::ListModels(endpoint, *impl_->http_client)) {
      if (entry.id != endpoint.model) continue;
      read = products::ProfileOf(entry);
      break;
    }
  } catch (const std::exception& e) {
    spdlog::debug("catalogue unreadable for {}; model profile stays unstated: {}",
                  endpoint.model, e.what());
  }
  impl_->profile = std::move(read);
  impl_->profile_key = key;
  return *impl_->profile;
}

int Runtime::ContextWindow() const {
  const products::ModelBinding current = CurrentModelBinding();
  if (current.context_window) return *current.context_window;
  const products::ModelProfile& profile = CurrentProfile();
  if (profile.max_input_tokens && *profile.max_input_tokens > 0) return *profile.max_input_tokens;
  return config::kDefaultContextWindow;
}

std::optional<products::ReasoningEffort> Runtime::ReasoningEffortOverride() const {
  if (!impl_->current_session) return std::nullopt;
  std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
  return impl_->current_session->Spec().ReasoningEffortOverride();
}

std::optional<int> Runtime::ReasoningBudgetOverride() const {
  if (!impl_->current_session) return std::nullopt;
  std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
  return impl_->current_session->Spec().ReasoningBudgetOverride();
}

void Runtime::SetReasoningEffort(std::optional<products::ReasoningEffort> effort) {
  SetSetting("reasoning_effort",
             effort ? boost::json::value(std::string(products::ReasoningEffortName(*effort)))
                    : boost::json::value());
}

void Runtime::SetReasoningBudget(std::optional<int> budget_tokens) {
  SetSetting("reasoning_budget",
             budget_tokens ? boost::json::value(*budget_tokens) : boost::json::value());
}

session::Overrides Runtime::Overrides() const {
  if (!impl_->current_session) return session::Overrides{};
  std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
  return impl_->current_session->Spec().overrides;
}

std::vector<session::SettingView> Runtime::Settings() const {
  return session::ViewSettings(ConfiguredModelBinding(), Overrides());
}

void Runtime::SetSetting(const std::string& name, const boost::json::value& raw) {
  const boost::json::value value =
      session::ParseSetting(name, raw, CurrentModelBinding(), CurrentProfile());
  {
    std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
    auto& overrides = DefaultSession()->Spec().overrides;
    if (value.is_null()) {
      overrides.erase(name);
    } else {
      overrides[name] = value;
    }
  }
  SaveCurrentSession();
}

void Runtime::ClearSettings() {
  {
    std::lock_guard<std::mutex> lock(impl_->overrides_mutex);
    DefaultSession()->Spec().overrides.clear();
  }
  SaveCurrentSession();
}

namespace {

std::string ContinuationFingerprint(const products::ModelBinding& endpoint) {
  return std::string(products::ProductName(endpoint.product)) + "|" +
         std::string(products::ProtocolName(endpoint.protocol)) + "|" + endpoint.model + "|" +
         endpoint.address;
}

void RecordTurnUsage(Session& session, const ExecutionResult& result,
                     const products::ModelBinding& endpoint) {
  std::string last_assistant;
  for (const session::MessageNode* node : session.Messages().Chain()) {
    if (std::holds_alternative<session::AssistantPayload>(node->payload)) last_assistant = node->id;
  }
  if (last_assistant.empty()) return;

  session::TurnUsage usage;
  usage.node_id = last_assistant;
  usage.duration_ms = result.timing.total_ms;
  usage.rounds = result.rounds;
  if (result.usage) {
    usage.prompt_tokens = result.usage->prompt_tokens;
    usage.completion_tokens = result.usage->completion_tokens;
    usage.total_tokens = result.usage->total_tokens;
    usage.cached_tokens = result.usage->cached_tokens;
    usage.reasoning_tokens = result.usage->reasoning_tokens;
    usage.cost = result.usage->cost;
  }
  if (!usage.cost && result.usage) {
    if (std::shared_ptr<products::RouteAdapter> adapter =
            products::RouteAdapterFor(endpoint.product, endpoint.protocol)) {
      usage.cost = adapter->CalculateCost(*result.usage);
    }
  }
  usage.unread = result.unread;
  usage.binding.agent = session.Spec().agent_name;
  usage.binding.product = products::ProductName(endpoint.product);
  usage.binding.protocol = products::ProtocolName(endpoint.protocol);
  usage.binding.address = endpoint.address;
  usage.binding.model = result.model;
  session.Usage().Record(usage);
}

}  // namespace

ExecutionResult Runtime::ProcessInput(const std::string& input, CancellationToken cancel_token,
                                      OutputCallback output_callback,
                                      CancellationToken command_stop_token,
                                      std::vector<Attachment> attachments, bool commands) {
  boost::asio::io_context ioc;
  auto done = boost::asio::co_spawn(
      ioc,
      [&]() -> boost::asio::awaitable<ExecutionResult> {
        co_return co_await ProcessInputAsync(input, ioc, cancel_token, output_callback,
                                             command_stop_token, std::move(attachments), commands);
      },
      boost::asio::use_future);
  ioc.run();
  return done.get();
}

boost::asio::awaitable<ExecutionResult> Runtime::ProcessInputAsync(
    const std::string& input, boost::asio::io_context& ioc,
    CancellationToken cancel_token,
    OutputCallback output_callback,
    CancellationToken command_stop_token,
    std::vector<Attachment> attachments,
    bool commands) {
  ExecutionResult result;
  try {
    BeginRequest();

    for (Tool* tool : impl_->toolbox.Tools()) {
      auto* asking = dynamic_cast<tools::AskDirTool*>(tool);
      if (asking != nullptr) asking->SetCancellationToken(cancel_token);
    }

    auto session = DefaultSession();

    if (commands && !input.empty() && input[0] == '/') {
      const CommandReply reply = impl_->command_router->Route(input, *session);
      result.content = reply.text;
      result.was_command = true;
      result.was_streamed = false;
      result.has_error = !reply.ok;
      if (!reply.ok) result.error_message = reply.text;
      SaveCurrentSession();
      co_return result;
    }

    std::vector<ContentBlock> carried;
    carried.reserve(attachments.size());
    for (Attachment& attachment : attachments) {
      const auto stored = impl_->pager.Attach(std::move(attachment.bytes), attachment.media_type,
                                        attachment.name);
      if (stored == nullptr) {
        Executor::RefuseTurn(result, "'" + attachment.name + "' is larger than this workspace's max_payload_bytes (" +
            std::to_string(impl_->pager.budget().max_payload_bytes) +
            "), so it was not sent. Raise `paging.max_payload_bytes` in agents.json, or attach "
            "something smaller");
        co_return result;
      }
      ContentBlock block;
      block.kind = attachment.kind;
      block.media_type = attachment.media_type;
      block.name = attachment.name;
      block.source = stored->id();
      carried.push_back(std::move(block));
    }

    const products::ModelBinding endpoint = CurrentModelBinding();
    const products::ModelProfile profile = CurrentProfile();

    // Admission: if the catalogue advertised supported_endpoints, the model may
    // only be used on routes it declares. Absent (unknown) is not a refusal.
    const std::string endpoint_path =
        std::string(llm::ProtocolSpecFor(endpoint.protocol).endpoint_path);
    if (!products::EndpointAdvertised(profile, endpoint_path)) {
      Executor::RefuseTurn(result, "model '" + endpoint.model + "' does not advertise the " +
                                     std::string(products::ProtocolName(endpoint.protocol)) +
                                     " endpoint (" + endpoint_path +
                                     ") in the catalogue's supported_endpoints");
      co_return result;
    }

    // Capability admission: refuse up front when the configured turn needs a
    // capability the model does not advertise. Absent (unknown) is not a refusal.
    const products::CapabilityRefusal capability_refusal =
        products::RefuseUnsupportedCapabilities(profile, impl_->toolbox.ToolDefinitions(),
                                                endpoint.response_schema,
                                                endpoint.reasoning.effort, carried);
    if (capability_refusal.refused) {
      Executor::RefuseTurn(result, "model '" + endpoint.model + "' " + capability_refusal.message);
      co_return result;
    }

    const std::string conversation_id = session->ConversationIdFor(endpoint);
    auto provider = session->CreateProvider(endpoint, impl_->http_client, conversation_id, profile);
    Continuation* continuation = nullptr;
    if (llm::SupportsServerState(endpoint.Route())) {
      continuation = &session->ContinuationState();
    }
    provider->SetPayloadLookup([this](const ContentBlock& block) -> std::string {
      const auto buffer = impl_->pager.FindPayload(block.source);
      return buffer ? buffer->payload() : std::string{};
    });
    impl_->executor->SetModelProfile(profile);
    Executor::Turn turn = Executor::Turn::For(*provider, impl_->toolbox);
    turn.output_callback = output_callback;
    turn.cancel_token = cancel_token;
    turn.command_stop_token = command_stop_token;
    turn.continuation = continuation;
    turn.endpoint_fingerprint = ContinuationFingerprint(endpoint);
    auto exec_result = co_await impl_->executor->ExecuteAsync(input, session->Messages(),
                                                        std::move(turn), std::move(carried), ioc);
    result = std::move(exec_result);
    RecordTurnUsage(*session, result, endpoint);
    SaveCurrentSession();
    co_return result;
  } catch (const boost::system::system_error& e) {
    Executor::FailTurn(result, e.code(), e.what());
    co_return result;
  } catch (const std::exception& e) {
    Executor::FailTurn(result, core::errc::invalid_request, e.what());
    co_return result;
  } catch (...) {
    Executor::FailTurn(result, core::errc::invalid_request, "unknown exception");
    co_return result;
  }
}

DelegationResult Runtime::Delegate(const Delegation& request) {
  DelegationResult result;

  if (!request.agent.empty()) {
    const bool path_like = request.agent == "." || request.agent == ".." ||
                           request.agent.find('/') != std::string::npos ||
                           request.agent.find('\\') != std::string::npos ||
                           std::filesystem::path(request.agent).is_absolute();
    if (path_like) {
      result.error = "a named delegate must be a child directory name, not a path: '" +
                     request.agent + "'";
      return result;
    }
  }

  const std::filesystem::path target =
      request.dir.empty()
          ? (request.agent.empty() ? impl_->workspace_root : impl_->workspace_root / request.agent)
          : request.dir;

  const std::filesystem::path table = target / ".pu" / "agents.json";
  std::error_code ec;
  if (!std::filesystem::exists(table, ec)) {
    result.error =
        "'" + target.string() +
        "' configures no agent: it has no .pu/agents.json. Write one with edit, in the "
        "shape of this workspace's own .pu/agents.json ({\"name\": \"<name>\", "
        "\"model_binding\": {\"product\": ..., \"model\": ...}}), then ask again.";
    return result;
  }

  if (!request.agent.empty()) {
    try {
      const config::AgentEntry child_config = config::LoadAgentConfig(table.string());
      if (child_config.name != request.agent) {
        result.error = "configuration at " + table.string() + " describes '" + child_config.name +
                       "', not requested agent '" + request.agent + "'";
        return result;
      }
    } catch (const std::exception& e) {
      result.error = std::string("could not ask '") + target.string() + "': " + e.what();
      return result;
    }
  }

  try {
    Runtime::Options child_options{
        .workspace_root = target,
        .config_path = {},
        .default_agent = request.agent,
        .cancel_token = request.cancel_token,
        .deadline = request.timeout.count() > 0
                        ? std::chrono::steady_clock::now() + request.timeout
                        : std::chrono::steady_clock::time_point{},
        .ephemeral = true,
        .delegated = true,
    };
    Runtime child(std::move(child_options));
    child.Initialize();

    result.agent = child.impl_->agent_manager->ActiveAgentName();
    if (const config::AgentEntry* child_entry =
            child.impl_->agent_manager->AgentConfig(result.agent)) {
      result.model = child_entry->model_binding.model;
    }

    const ExecutionResult answered =
        child.ProcessInput(request.prompt, request.cancel_token);
    if (const auto session = child.DefaultSession()) {
      const session::SessionUsageTotal usage = session->Usage().Total();
      result.prompt_tokens = usage.prompt_tokens;
      result.completion_tokens = usage.completion_tokens;
      result.cached_tokens = usage.cached_tokens;
      result.turns = usage.turns;
      result.cost = usage.cost;
    }
    child.Shutdown();

    result.stopped = request.cancel_token.IsCancelled();
    if (result.stopped) {
      result.error = "'" + target.string() +
                     "' was still answering when the turn was stopped, so its answer was "
                     "dropped. Ask again if the answer is still wanted";
      return result;
    }
    if (child.impl_->turn_deadline != std::chrono::steady_clock::time_point{} &&
        std::chrono::steady_clock::now() >= child.impl_->turn_deadline) {
      result.error = "'" + target.string() + "' did not answer within " +
                     std::to_string(request.timeout.count()) +
                     "ms. Ask something smaller, or give it longer";
      return result;
    }

    if (answered.has_error) {
      result.error = answered.error_message.empty() ? answered.content : answered.error_message;
      return result;
    }
    if (answered.was_command) {
      result.error = "the question began with '/' and was read as a pu command, not a question: "
                     "'" + request.prompt +
                     "'. Reword it so it does not start with a slash";
      return result;
    }
    if (answered.content.empty()) {
      result.error = "'" + target.string() +
                     "' answered with nothing. Ask again in more specific terms, or ask "
                     "something smaller";
      return result;
    }
    result.answer = answered.content;
    return result;
  } catch (const std::exception& e) {
    result.error = std::string("could not ask '") + target.string() + "': " + e.what();
    return result;
  }
}

void Runtime::SetDefaultAgent(const std::string& agent_name) {
  impl_->default_agent_override = agent_name;
}

bool Runtime::StopRequested() const {
  if (impl_->turn_cancel && impl_->turn_cancel.IsCancelled()) return true;
  if (impl_->turn_deadline != std::chrono::steady_clock::time_point{} &&
      std::chrono::steady_clock::now() >= impl_->turn_deadline) {
    return true;
  }
  return platform::ShutdownRequested();
}

void Runtime::RegisterBuiltinTools(const config::AgentEntry& agent) {
  impl_->pager.SetBudget(agent.paging);

  if (config::EnablesTool(agent, "bash")) {
    impl_->toolbox.RegisterTool(std::make_unique<tools::BashTool>(
        ResolveWorkspacePath(impl_->workspace_root, agent.security.sandbox_root).string(), impl_->pager));
  }
  if (config::EnablesTool(agent, "read_file"))
    impl_->toolbox.RegisterTool(std::make_unique<tools::ReadFileTool>(impl_->pager));
  if (config::EnablesTool(agent, "edit"))
    impl_->toolbox.RegisterTool(std::make_unique<tools::EditTool>());
  if (config::EnablesTool(agent, "ask_dir") && !impl_->delegated) {
    impl_->toolbox.RegisterTool(std::make_unique<tools::AskDirTool>(impl_->workspace_root, agent.delegates,
                                                              &impl_->pager, impl_->turn_cancel));
  }
  if (config::EnablesTool(agent, "web_search")) {
    const char* env_address = std::getenv("WEB_SEARCH_ADDRESS");
    if (env_address == nullptr) {
      spdlog::warn("web_search is enabled for agent '{}' but WEB_SEARCH_ADDRESS is unset; "
                   "the tool will not be registered", agent.name);
    } else {
      const char* env_key = std::getenv("TENCENT_API_KEY");
      const std::string api_key = env_key != nullptr ? env_key : "";
      impl_->toolbox.RegisterTool(std::make_unique<tools::WebSearchTool>(
          env_address, api_key, impl_->http_client));
    }
  }
  if (config::EnablesTool(agent, "speak")) {
    impl_->toolbox.RegisterTool(std::make_unique<tools::SpeakTool>(
        agent.model_binding, impl_->http_client));
  }
  if (config::EnablesTool(agent, "transcribe")) {
    impl_->toolbox.RegisterTool(std::make_unique<tools::TranscribeTool>(
        agent.model_binding, agent.transcription, impl_->http_client));
  }
}

void Runtime::RegisterMcpTools(const config::AgentEntry& agent) {
  for (std::size_t i = 0; i < impl_->mcp_clients.size(); ++i) {
    auto client = impl_->mcp_clients[i];
    const std::string& server_name = client->ServerName();

    std::vector<ToolDefinition> tools;
    try {
      tools = client->ListTools();
    } catch (const std::exception& e) {
      spdlog::warn("Skipping MCP server '{}' - {}", server_name, e.what());
      continue;
    }

    for (const auto& t : tools) {
      if (!config::EnablesTool(agent, "mcp." + server_name + "." + t.name)) continue;
      auto mcp_tool = std::make_unique<runtime::McpTool>(client, t, server_name);
      if (!impl_->toolbox.RegisterTool(std::move(mcp_tool))) {
        spdlog::warn("Skipping MCP tool '{}' from '{}' - the server reported no name", t.name,
                     server_name);
        continue;
      }
      spdlog::debug("Registered MCP tool: mcp.{}.{}", server_name, t.name);
    }
  }
}

void Runtime::RebuildToolbox(const config::AgentEntry& agent) {
  mcp::DisconnectMcpServers(impl_->mcp_clients);
  impl_->mcp_clients = mcp::ConnectMcpServers(agent.mcp_servers);

  impl_->toolbox.Clear();
  RegisterBuiltinTools(agent);
  RegisterMcpTools(agent);

  auto security = agent.security;
  security.sandbox_root = ResolveWorkspacePath(impl_->workspace_root, security.sandbox_root).string();

  impl_->executor->Configure(security, config::ComposeSystemPrompt(agent));
  impl_->agent_manager->SetActiveAgent(agent.name);
}

void Runtime::Activate(const config::AgentEntry& agent) {
  RebuildToolbox(agent);
  if (!impl_->current_session) return;
  try {
    impl_->current_session->SetAgent(agent.name);
  } catch (const std::exception& e) {
    spdlog::warn("Failed to sync session config: {}", e.what());
    return;
  }
  impl_->current_session->ContinuationState() = {};
  SaveCurrentSession();
}

void Runtime::SwitchAgent(const config::AgentEntry& new_agent) {
  if (impl_->agent_manager->ActiveAgentName() == new_agent.name) return;
  Activate(new_agent);
}

void Runtime::SwitchModelBinding(const products::ModelBinding& endpoint) {
  config::UpdateAgentModelBinding(
      impl_->config_path, config::ModelBindingUpdate{
                              .product = products::ProductName(endpoint.product),
                              .protocol = std::string(products::ProtocolName(endpoint.protocol)),
                              .model = endpoint.model,
                              .address = endpoint.address,
                              .temperature = endpoint.temperature,
                              .max_tokens = endpoint.max_tokens,
                              .top_p = endpoint.top_p,
                              .frequency_penalty = endpoint.frequency_penalty,
                              .presence_penalty = endpoint.presence_penalty,
                              .seed = endpoint.seed,
                              .context_window = endpoint.context_window,
                              .reasoning_effort = endpoint.reasoning.effort,
                              .reasoning_budget = endpoint.reasoning.budget_tokens,
                          });

  if (impl_->current_session) impl_->current_session->ContinuationState() = {};
  config::AgentEntry switched = ActiveAgent();
  switched.model_binding = endpoint;
  // The key belongs to the product: the endpoint in force takes the key of the
  // product it names, never the one the product it replaces was using.
  switched.model_binding.api_key = products::ApiKeyFromEnvironment(switched.model_binding.product);
  std::vector<config::AgentEntry> entries;
  for (const auto& name : impl_->agent_manager->AgentNames()) {
    const auto* entry = impl_->agent_manager->AgentConfig(name);
    entries.push_back(entry->name == switched.name ? switched : *entry);
  }
  impl_->agent_manager->LoadAgentConfigs(entries);
}

void Runtime::SetTranscription(const config::TranscriptionPatch& patch) {
  config::UpdateAgentTranscription(impl_->config_path, patch);
  const std::string active = impl_->agent_manager->ActiveAgentName();
  std::vector<config::AgentEntry> entries;
  for (const auto& name : impl_->agent_manager->AgentNames()) {
    const config::AgentEntry* entry = impl_->agent_manager->AgentConfig(name);
    if (name == active) {
      config::AgentEntry switched = config::LoadAgentConfig(impl_->config_path);
      entries.push_back(std::move(switched));
    } else {
      entries.push_back(*entry);
    }
  }
  impl_->agent_manager->LoadAgentConfigs(entries);
}

}  // namespace pu
