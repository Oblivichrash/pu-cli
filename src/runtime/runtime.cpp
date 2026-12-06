// SPDX-License-Identifier: GPL-3.0-only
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
#include "pu/core/workspace_path.hpp"

#include "pu/config/agents.hpp"
#include "pu/agent_tools/ask_dir_tool.hpp"
#include "pu/agent_tools/read_file.hpp"
#include "pu/core/logging.hpp"
#include "pu/core/text.hpp"
#include "pu/core/base.hpp"
#include "pu/core/beast_http_client.hpp"
#include "pu/core/platform.hpp"
#include "pu/session/session.hpp"
#include "pu/llm/protocol_spec.hpp"
#include "pu/llm/streaming_provider.hpp"
#include "pu/agent_tools/bash.hpp"
#include "pu/agent_tools/write_file.hpp"
#include "pu/runtime/mcp_tool.hpp"

namespace pu {
namespace {

// A session this build cannot read is moved aside rather than left to be overwritten by
// the first save of the fresh conversation that replaces it. The backup is one file, so a
// second unreadable session replaces it: a backup left unread is one nobody needed.
void SetAside(const std::filesystem::path& path, const std::string& reason) {
  std::filesystem::path backup = path;
  backup += ".bak";

  std::error_code ec;
  std::filesystem::rename(path, backup, ec);

  spdlog::error(
      "session.json cannot be loaded by this build, so a fresh conversation starts.\n"
      "  file:    {}\n"
      "  reason:  {}\n"
      "  kept at: {}",
      path.string(), reason, ec ? "(left in place: " + ec.message() + ")" : backup.string());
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
      // The stream is closed by scope exit: Windows refuses to rename a file with an
      // open handle, so the set-aside below would silently do nothing.
      SetAside(path, std::string("body does not parse: ") + e.what());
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
  SetAside(path, reason);
  return nullptr;
}

// The highest rank the transcript already carries. A pager opening that transcript has to
// continue from it: ranks only compare against each other, so a fresh one starting at 1 would
// rank every run made after a restart below every page read before it, and supersession would
// never fire again.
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

void Runtime::Initialize(const std::string& config_path) {
  if (is_initialized_) return;

  if (workspace_root_.empty()) workspace_root_ = std::filesystem::current_path();

  // Before the logger is built: `LogDir` and `FindConfigPath` read their relative paths
  // against this, and a run started with `-C` has to write its log and find its table under
  // the directory it named. Setting it after `InitLogging` would put this run's log in
  // whichever directory the shell was in.
  pu::SetWorkspaceRoot(workspace_root_);

  // A Runtime is constructed in place for a delegated turn, so this runs more than once per
  // process. The first caller sets the destination and the level; a child cannot lower the
  // parent's verbosity or reopen the log file under it.
  if (!pu::IsLoggingInitialized()) {
    std::string log_level = std::getenv("PU_LOG_LEVEL") ? std::getenv("PU_LOG_LEVEL") : "";
    pu::InitLogging(log_level);
  }

  std::string cfg_path =
      config_path.empty() ? (workspace_root_ / ".pu" / "agents.json").string() : config_path;

  const char* explicit_config = std::getenv("PU_AGENTS_CONFIG");
  if (explicit_config && *explicit_config) {
    if (!std::filesystem::exists(explicit_config)) {
      throw GenericError(std::string("PU_AGENTS_CONFIG points at a missing file: ") + explicit_config);
    }
    cfg_path = explicit_config;
  } else if (!std::filesystem::exists(cfg_path)) {
    cfg_path = config::FindConfigPath();
  }
  if (cfg_path.empty()) {
    throw GenericError("Configuration file not found. Place agents.json in ./.pu/ or ~/.pu/.");
  }

  config_path_ = cfg_path;

  auto agents_cfg = config::LoadAgentConfig(cfg_path);

  // A delegated turn may name the agent it wants. One file still carries one agent, so the name
  // is a check on the file rather than a selection inside it: a child directory that answers as
  // something else has been pointed at the wrong table.
  if (!default_agent_override_.empty() && agents_cfg.name != default_agent_override_) {
    throw GenericError("configuration at " + cfg_path + " describes '" + agents_cfg.name +
                       "', not requested agent '" + default_agent_override_ + "'");
  }

  // One file, one agent. There is no second name to choose between, so the file's own is the
  // one that runs.
  const std::string& active_agent = agents_cfg.name;

  agent_manager_ = std::make_unique<AgentManager>();
  agent_manager_->SetActiveAgent(active_agent);
  agent_manager_->LoadAgentConfigs({agents_cfg});

  command_router_ = std::make_unique<CommandRouter>(*this);

  executor_ = std::make_unique<Executor>();
  // The executor is the only place a turn spends its time, so it is the place that has to hear
  // about a deadline: the token it already receives covers a caller that cancels, and this covers
  // the two stops that have no token. A runtime that is never delegated leaves both unset, and
  // then the check answers `ShutdownRequested()` alone, which is what it answered before.
  executor_->SetStopCheck([this] { return StopRequested(); });
  http_client_ = std::make_shared<pu::http::BeastHttpClient>();

  RebuildToolbox(agents_cfg);

  // An ephemeral runtime wakes up with no past: a stored conversation belongs to the world
  // that asked for it, and this one was asked to answer a question, not to continue one.
  const auto session_path = workspace_root_ / ".pu" / "session.json";
  if (!ephemeral_ && std::filesystem::exists(session_path)) {
    current_session_ = LoadSessionFromFile(session_path);
    // A page read before the restart keeps its place in the order, so the runs made after it
    // arrive behind it rather than at the front.
    if (current_session_ != nullptr) {
      pager_.ContinueRankingFrom(HighestRankIn(*current_session_));
    }
  }

  if (current_session_) {
    auto& spec = current_session_->Spec();
    // A session remembers which agent spoke, and that is the agent the file names. The one
    // thing that can differ is a session written by a run against a file that has since been
    // renamed: the name it carries is then not a choice but a leftover, so it is corrected and
    // said out loud rather than silently honoured.
    if (spec.agent_name != active_agent) {
      spdlog::warn("Session names an agent that is not configured: {}; using {}", spec.agent_name,
                   active_agent);
      spec.agent_name = active_agent;
    }
  }

  is_initialized_ = true;
}

void Runtime::Shutdown() {
  SaveCurrentSession();
  mcp::DisconnectMcpServers(mcp_clients_);
  // Async logging only writes on its own schedule, so a process that ends abruptly would leave
  // the last lines, which are the ones that explain the ending, unwritten.
  FlushLogging();
  // The root was this run's, and the run is over: a second Runtime in the same process gets to
  // say where its own is. Leaving it set pointed every later reader of `LogDir` and
  // `FindConfigPath` at this run's directory, which by then may not exist.
  pu::SetWorkspaceRoot({});
}

void Runtime::SaveCurrentSession() {
  if (!current_session_ || ephemeral_) return;
  // A run that changed nothing has nothing to write. `models`, `probe` and `check` open a
  // runtime to read what it would answer, and an unconditional save left a session file in
  // every directory they were run in -- a read-only question that edited the workspace. The
  // graph is the one thing a turn appends to, so an empty one means this run never said
  // anything and the file on disk is still the truth.
  if (current_session_->Messages().Graph().Size() == 0) return;
  auto path = workspace_root_ / ".pu" / "session.json";
  std::filesystem::create_directories(path.parent_path());
  std::ofstream file(path);
  if (file.is_open()) {
    auto j = current_session_->Serialize();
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

std::shared_ptr<Session> Runtime::DefaultSession() {
  if (current_session_) return current_session_;

  auto session = std::make_shared<Session>();
  session->SetAgent(agent_manager_->ActiveAgentName());

  current_session_ = session;
  return current_session_;
}

const config::AgentEntry& Runtime::ActiveAgent() const {
  return *agent_manager_->AgentConfig(agent_manager_->ActiveAgentName());
}

model::Backend Runtime::ConfiguredBackend() const {
  // Through the index rather than a copy, because a switch rewrites the entry in place and
  // every later read of the backend has to see the rewrite.
  return ActiveAgent().backend;
}

model::Backend Runtime::CurrentBackend() const {
  const model::Backend backend = ConfiguredBackend();
  if (!current_session_) return backend;
  return session::InForce::Resolve(backend, Overrides()).backend;
}

ThinkingLevel Runtime::CurrentThinkingLevel() const { return CurrentBackend().thinking; }

int Runtime::ContextWindow() const {
  // The file's figure, and nothing else. A catalogue read here would be a network call under the
  // session's lock, and this build's HTTP client has no deadline to end it.
  return ConfiguredBackend().context_window.value_or(0);
}

std::optional<ThinkingLevel> Runtime::ThinkingOverride() const {
  if (!current_session_) return std::nullopt;
  std::lock_guard<std::mutex> lock(overrides_mutex_);
  return current_session_->Spec().ThinkingOverride();
}

void Runtime::SetThinkingLevel(std::optional<ThinkingLevel> level) {
  SetSetting("thinking", level ? boost::json::value(ThinkingLevelName(*level))
                               : boost::json::value());
}

session::Overrides Runtime::Overrides() const {
  if (!current_session_) return session::Overrides{};
  std::lock_guard<std::mutex> lock(overrides_mutex_);
  return current_session_->Spec().overrides;
}

std::vector<session::SettingView> Runtime::Settings() const {
  return session::ViewSettings(ConfiguredBackend(), Overrides());
}

void Runtime::SetSetting(const std::string& name, const boost::json::value& raw) {
  // Checked before it is stored, so a value nothing can read is never written to a session.
  const boost::json::value value = session::ParseSetting(name, raw);
  {
    std::lock_guard<std::mutex> lock(overrides_mutex_);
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
    std::lock_guard<std::mutex> lock(overrides_mutex_);
    DefaultSession()->Spec().overrides.clear();
  }
  SaveCurrentSession();
}

namespace {

std::string ContinuationFingerprint(const model::Backend& backend) {
  return std::string(model::GatewayName(backend.gateway)) + "|" +
         (backend.protocol ? std::string(model::ProtocolName(*backend.protocol)) : std::string()) +
         "|" + backend.model + "|" + backend.host;
}

// What this turn cost, filed against the node it produced.
//
// A turn that ran tools leaves several assistant nodes; the reply a reader sees is the last
// one, so that is the node the cost is filed under, and `rounds` says how many provider calls
// stand behind it. A turn that produced no assistant node — an error, a command — spent
// nothing worth a line.
void RecordTurnUsage(Session& session, const ExecutionResult& result,
                     const model::Backend& backend) {
  if (!result.usage) return;
  std::string last_assistant;
  for (const session::MessageNode* node : session.Messages().Chain()) {
    if (std::holds_alternative<session::AssistantPayload>(node->payload)) last_assistant = node->id;
  }
  if (last_assistant.empty()) return;

  session::TurnUsage usage;
  usage.node_id = last_assistant;
  usage.rounds = result.rounds;
  usage.prompt_tokens = result.usage->prompt_tokens;
  usage.completion_tokens = result.usage->completion_tokens;
  usage.cached_tokens = result.usage->cached_tokens;
  usage.cost = result.usage->cost;
  usage.model = result.model;
  usage.gateway = model::GatewayName(backend.gateway);
  session.Usage().Record(usage);
}

}  // namespace

ExecutionResult Runtime::ProcessInput(const std::string& input, CancelToken cancel_token,
                                      TokenCallback content_callback,
                                      ToolCallbacks tool_callbacks,
                                      TokenCallback reasoning_callback,
                                      CancelToken command_stop_token,
                                      std::vector<Attachment> attachments, bool commands) {
  ExecutionResult result;
  try {
    BeginRequest();

    // The tools were built before this turn existed, so the stop this turn was given has to be
    // handed to them now: a page cancels a turn rather than a runtime, and a token captured at
    // build time would be the previous turn's. Delegation is the one tool that outlives its own
    // turn while it waits, which is why it is the one that needs the current token.
    for (Tool* tool : toolbox_.Tools()) {
      auto* asking = dynamic_cast<agent_tools::AskDirTool*>(tool);
      if (asking != nullptr) asking->SetCancelToken(cancel_token);
    }

    auto session = DefaultSession();

    if (commands && !input.empty() && input[0] == '/') {
      const CommandReply reply = command_router_->Route(input, *session);
      result.content = reply.text;
      result.was_command = true;
      result.was_streamed = false;
      result.has_error = !reply.ok;
      if (!reply.ok) result.error_message = reply.text;
      SaveCurrentSession();
      return result;
    }

    // Stored before the turn starts, so a block that names a buffer is never handed to a
    // projection that cannot find it. A payload over the bound is refused here, where the file's
    // name is still in hand and the refusal can say it.
    std::vector<ContentBlock> carried;
    carried.reserve(attachments.size());
    for (Attachment& attachment : attachments) {
      const auto stored = pager_.Attach(std::move(attachment.bytes), attachment.media_type,
                                        attachment.name);
      if (stored == nullptr) {
        result.has_error = true;
        result.error_message =
            "'" + attachment.name + "' is larger than this workspace's max_payload_bytes (" +
            std::to_string(pager_.budget().max_payload_bytes) +
            "), so it was not sent. Raise `paging.max_payload_bytes` in agents.json, or attach "
            "something smaller";
        return result;
      }
      ContentBlock block;
      block.kind = attachment.kind;
      block.media_type = attachment.media_type;
      block.name = attachment.name;
      block.source = stored->id();
      carried.push_back(std::move(block));
    }

    const model::Backend backend = CurrentBackend();
    auto provider = session->CreateProvider(backend, http_client_);
    Continuation* continuation = nullptr;
    if (backend.protocol && llm::ProtocolSpecs()[static_cast<std::size_t>(*backend.protocol)]
                                .capabilities.server_state) {
      continuation = &session->ContinuationState();
    }
    // Where an attachment's bytes are. The runtime holds the pager, so the projection asks
    // here; the `llm` layer never learns what a buffer is.
    if (auto* streaming = dynamic_cast<StreamingProvider*>(provider.get())) {
      streaming->SetPayloadLookup([this](const ContentBlock& block) -> std::string {
        const auto buffer = pager_.FindPayload(block.source);
        return buffer ? buffer->payload() : std::string{};
      });
    }
    auto exec_result =
        executor_->Execute(input, session->Messages(),
                           {.provider = provider.get(),
                            .toolbox = &toolbox_,
                            .content_callback = content_callback,
                            .tool_callbacks = tool_callbacks,
                            .reasoning_callback = reasoning_callback,
                            .cancel_token = cancel_token,
                            .command_stop_token = command_stop_token,
                            .continuation = continuation,
                            .backend_fingerprint = ContinuationFingerprint(backend)},
                           std::move(carried));
    result = std::move(exec_result);
    RecordTurnUsage(*session, result, backend);
    SaveCurrentSession();
    return result;
  } catch (const std::exception& e) {
    result.has_error = true;
    result.error_message = e.what();
    return result;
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

  // A named agent lives in the child directory of the same name. A caller that already resolved
  // a directory supplies it; the CLI only supplies a name, so it is resolved here once.
  const std::filesystem::path target =
      request.dir.empty()
          ? (request.agent.empty() ? workspace_root_ : workspace_root_ / request.agent)
          : request.dir;

  const std::filesystem::path table = target / ".pu" / "agents.json";
  std::error_code ec;
  if (!std::filesystem::exists(table, ec)) {
    // The remedy rides with the refusal. A model that is told only what is missing asks the
    // same question again, because "no table here" names no action it can take; the file it
    // would have to write is the action, and it is one line of a shape it already knows.
    result.error =
        "'" + target.string() +
        "' configures no agent: it has no .pu/agents.json. Write one with write_file, in the "
        "shape of this workspace's own .pu/agents.json ({\"name\": \"<name>\", "
        "\"backend\": {\"gateway\": ..., \"model\": ...}}), then ask again.";
    return result;
  }

  // Check the child's identity before constructing its runtime. A child whose file names another
  // agent is a bad target, not a child turn: building a runtime would install its logger and
  // workspace root in a directory the caller is about to leave, and on Windows the open log file
  // would keep that directory from being cleaned up.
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
    Runtime child;
    child.workspace_root_ = target;
    // Ephemeral on both sides: the other directory's stored conversation is neither read nor
    // written, so the same question asked twice costs the same and means the same.
    child.SetEphemeral();
    if (!request.agent.empty()) child.SetDefaultAgent(request.agent);
    // The one hop this chain is made of: the child registers no `ask_dir` of its own, so the
    // rule that a delegation cannot delegate is a fact about which toolbox was built.
    child.delegated_ = true;
    // The asking turn's stop reaches the child as its own, so the stop lands in the turn that is
    // waiting rather than in the one that has already handed the question over.
    child.turn_cancel_ = request.cancel_token;
    if (request.timeout.count() > 0) {
      child.turn_deadline_ = std::chrono::steady_clock::now() + request.timeout;
    }
    child.Initialize();

    const ExecutionResult answered =
        child.ProcessInput(request.prompt, request.cancel_token);
    if (const auto session = child.DefaultSession()) result.usage = session->Usage().Total();
    child.Shutdown();

    // Read before the error branches: a stopped turn ends with no reply and no error, and the
    // two refusals below would otherwise describe it as an empty answer.
    result.stopped = request.cancel_token && request.cancel_token->load(std::memory_order_acquire);
    if (result.stopped) {
      result.error = "'" + target.string() +
                     "' was still answering when the turn was stopped, so its answer was "
                     "dropped. Ask again if the answer is still wanted";
      return result;
    }
    if (child.turn_deadline_ != std::chrono::steady_clock::time_point{} &&
        std::chrono::steady_clock::now() >= child.turn_deadline_) {
      // Named as a ceiling rather than as a failure: the turn did nothing wrong, it ran out of
      // the time it was given, and the number is what a caller changes.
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
      // A line the asking agent meant as a question, read as a command, is not an answer: the
      // text it produced is a page of help or a setting, and handing it back as a conclusion
      // would report something nobody asked for. Nothing was asked of a provider either, so
      // this is a mistake in the call rather than a turn that went wrong. The prompt is
      // therefore named as the thing to change, since it is the only input this call controls.
      result.error = "the question began with '/' and was read as a pu command, not a question: "
                     "'" + request.prompt +
                     "'. Reword it so it does not start with a slash";
      return result;
    }
    if (answered.content.empty()) {
      // Not retried with the same words: an empty turn is a fact about the question or the
      // provider, and the honest next move is to say more, not to say it again.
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

// The definition the tool calls through. It builds the runtime a delegated turn needs and asks
// it for the turn, so a tool that states a question links nothing above itself: the tools say
// what they want and this says how it is done.
DelegationResult RunDelegatedTurn(const Delegation& request) {
  Runtime runtime;  // The turn runs a whole runtime of its own, which is what reads the files.
  return runtime.Delegate(request);
}

void Runtime::SetDefaultAgent(const std::string& agent_name) {
  default_agent_override_ = agent_name;
}

bool Runtime::StopRequested() const {
  // A delegated turn's stop is three things folded into one question. The caller's token is the
  // one a person pressed a button for; the deadline is the one nobody pressed anything for; and a
  // shutting-down process is a stop that was never asked for and cannot be reported to anybody,
  // so it is answered here rather than surfacing as a failed turn in a log nobody reads.
  if (turn_cancel_ && turn_cancel_->load(std::memory_order_acquire)) return true;
  if (turn_deadline_ != std::chrono::steady_clock::time_point{} &&
      std::chrono::steady_clock::now() >= turn_deadline_) {
    return true;
  }
  return platform::ShutdownRequested();
}

void Runtime::RegisterBuiltinTools(const config::AgentEntry& agent) {
  // The budget is the store's, and the tool reads it from there: one owner for the page
  // size and the retention, applied before the tool that will obey it is built.
  pager_.SetBudget(agent.paging);

  // Which builtins this agent has. An empty list means every one of them, which is what a
  // table written before the field existed meant and must keep meaning. A tool named here and
  // not registered is the entry's mistake and `pu check` refuses it, so this reads the list
  // rather than validating it a second time.
  const auto has = [&](const char* name) {
    if (agent.tools.empty()) return true;
    return std::find(agent.tools.begin(), agent.tools.end(), name) != agent.tools.end();
  };

  if (has("bash")) {
    toolbox_.RegisterTool(std::make_unique<agent_tools::BashTool>(
        ResolveWorkspacePath(workspace_root_, agent.security.sandbox_root).string(), pager_));
  }
  if (has("write_file")) toolbox_.RegisterTool(std::make_unique<agent_tools::WriteFileTool>());
  // The store this tool writes to is the one the projection reads back from, so a picture it
  // opens is a picture the next request can carry; one pager per runtime is why that holds.
  if (has("read_file")) toolbox_.RegisterTool(std::make_unique<agent_tools::ReadFileTool>(pager_));
  // A runtime that is itself answering a delegated turn gets no way to ask one further: the
  // chain that could grow is the one a tool starts, and this is where it does not start.
  if (has("ask_dir") && !delegated_) {
    // The turn's own stop is handed over per turn (see ProcessInput), since the toolbox outlives
    // the turn that built it; a runtime with no turn in flight hands over nothing, and the
    // delegate's deadline is what stops it then.
    // The pager is this runtime's own, so an answer's rank continues the transcript's and a
    // second answer to one question supersedes the first. Without it the answer went in as
    // prose with no origin, and prose is never superseded.
    toolbox_.RegisterTool(std::make_unique<agent_tools::AskDirTool>(workspace_root_, agent.delegates,
                                                              &pager_, turn_cancel_));
  }
}

void Runtime::RegisterMcpTools() {
  for (std::size_t i = 0; i < mcp_clients_.size(); ++i) {
    auto client = mcp_clients_[i];
    const std::string& server_name = client->ServerName();

    std::vector<ToolDefinition> tools;
    try {
      tools = client->ListTools();
    } catch (const std::exception& e) {
      spdlog::warn("Skipping MCP server '{}' - {}", server_name, e.what());
      continue;
    }

    for (const auto& t : tools) {
      auto mcp_tool = std::make_unique<runtime::McpTool>(client, t, server_name);
      if (!toolbox_.RegisterTool(std::move(mcp_tool))) {
        spdlog::warn("Skipping MCP tool '{}' from '{}' - the server reported no name", t.name,
                     server_name);
        continue;
      }
      spdlog::debug("Registered MCP tool: mcp.{}.{}", server_name, t.name);
    }
  }
}

void Runtime::RebuildToolbox(const config::AgentEntry& agent) {
  mcp::DisconnectMcpServers(mcp_clients_);
  mcp_clients_ = mcp::ConnectMcpServers(agent.mcp_servers);

  toolbox_.Clear();
  RegisterBuiltinTools(agent);
  RegisterMcpTools();

  auto security = agent.security;
  security.sandbox_root = ResolveWorkspacePath(workspace_root_, security.sandbox_root).string();
  executor_->SetSecurityPolicy(std::move(security));
  executor_->SetSystemPrompt(agent.backend.system_prompt.value_or(""));
  executor_->SetAgentIdentity(agent.name, agent.description);
  // Same source as ContextWindow(): the file's own figure, read here so the executor can say
  // what a gateway's refusal means and how full the last request was.
  executor_->SetContextWindow(agent.backend.context_window.value_or(0));
  agent_manager_->SetActiveAgent(agent.name);
}

void Runtime::Activate(const config::AgentEntry& agent) {
  RebuildToolbox(agent);
  if (!current_session_) return;
  try {
    current_session_->SetAgent(agent.name);
  } catch (const std::exception& e) {
    spdlog::warn("Failed to sync session config: {}", e.what());
    return;
  }
  current_session_->ContinuationState() = {};
  SaveCurrentSession();
}

void Runtime::SwitchAgent(const config::AgentEntry& new_agent) {
  if (agent_manager_->ActiveAgentName() == new_agent.name) return;
  Activate(new_agent);
}

void Runtime::SwitchBackend(const model::Backend& backend) {
  if (current_session_) current_session_->ContinuationState() = {};
  // One agent has one backend: a switch replaces it in place, so the name and the tooling the
  // agent was configured with stay as they are and no second agent appears. The entry is also
  // written back into the index, because every read of the backend (CurrentBackend, the toolbox,
  // a new session) goes through that index rather than through a copy held elsewhere.
  config::AgentEntry switched = ActiveAgent();
  switched.backend = backend;
  std::vector<config::AgentEntry> entries;
  for (const auto& name : agent_manager_->AgentNames()) {
    const auto* entry = agent_manager_->AgentConfig(name);
    entries.push_back(entry->name == switched.name ? switched : *entry);
  }
  agent_manager_->LoadAgentConfigs(entries);

  // The index is what `ConfiguredBackend` reads through `spec.agent_name`, so the new entry is
  // already reachable and no re-activation is needed to make it so. Calling `Activate` here would
  // rebuild the toolbox on every address edit -- reconnecting every MCP server and re-registering
  // every builtin -- for a change that touches one string, and it would do it before a session
  // exists, where the toolbox has nothing to rebuild from.

  // The file follows, so the choice outlives the process: a session remembers which agent is
  // speaking, and the file remembers what it speaks through. A file that cannot be written
  // leaves the switch in memory only for this run, and says so rather than pretending.
  //
  // The host goes with them. A value spelled `${VAR}` is written back as spelled, and `""` is
  // written as the absence of the key, so emptying the field in the page restores the gateway's
  // own default rather than pinning an address that resolves to nothing.
  try {
    // The level is spelled the way the file spells it: `default` is what the loader reads back as
    // "no level", so writing the enum's own name here would leave a word the loader does not know.
    const std::string thinking = backend.thinking == ThinkingLevel::kServerDefault
                                     ? std::string("default")
                                     : ThinkingLevelName(backend.thinking);
    config::UpdateAgentBackend(
        config_path_, config::BackendUpdate{
                         .gateway = model::GatewayName(backend.gateway),
                         // Only a second route is spelled out; the first is the absence of the key.
                         .protocol = backend.protocol && *backend.protocol != model::DefaultRoute(backend.gateway).protocol
                                     ? std::string(model::ProtocolName(*backend.protocol))
                                     : std::string(),
                         .model = backend.model,
                                                 .host = backend.host,
                                                 .temperature = backend.temperature,
                                                 .max_tokens = backend.max_tokens,
                                                 .top_p = backend.top_p,
                                                 .seed = backend.seed,
                                                 .context_window = backend.context_window,
                                                 .transcription_host =
                                                     backend.transcription_host.value_or(""),
                                                 .transcription_path = backend.transcription_path,
                                                 .thinking = thinking,
                                             });
  } catch (const std::exception& e) {
    spdlog::error("Backend switched for this run only: {}", e.what());
  }
}

}  // namespace pu
