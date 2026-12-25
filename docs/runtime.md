# Runtime, lifecycle, and cancellation

How one `Runtime` instance is built, stopped, and shared between the CLI and `pu serve`.

## Runtime Lifecycle & Dependency Injection

`Runtime` is not a singleton; `main()` constructs one instance and owns its collaborators as `unique_ptr` members:

| Method | Responsibility |
|---|---|
| `Initialize(config_path)` | Loads `agents.json` (`./.pu/` or `~/.pu/`), creates `AgentManager`, `Executor`, `CommandRouter`, builds the default toolbox, restores `<workspace>/.pu/session.json` if present |
| `ProcessInput(input, ...)` | Blocking adapter over `ProcessInputAsync`; runs the same command/message path and saves the session on the caller's `io_context` |
| `Shutdown()` | Saves `<workspace>/.pu/session.json` |
| `SwitchAgent(agent)` | Updates the active agent and rebuilds the toolbox |

### Web server lifecycle

`pu serve` runs the same `Runtime` instance behind a Boost.Beast front-end:

1. `Runtime::Initialize()` loads `agents.json` and restores the session; `serve::RunServer` (`src/serve/serve_server.cpp`) mounts `web/` and registers HTTP routes on the address/port from the CLI, environment, or `serve` block.
2. An `io_context` drives the `tcp::acceptor` (`reuse_address` before bind); the bound port is read back from the acceptor so port `0` works and `/api/session` reports it. There is no local server registry.
3. Each connection gets its own strand and asynchronous read/write, so an idle preconnect cannot stall other pages; request line and headers have a 30s deadline, and `/ws` upgrades pass to `WebSocketConnection`.
4. One session owns one page: a second upgrade gets `busy` and closes at accept time. The `?client=` tab name lets the same tab reclaim the session (closing its old socket) while another tab or an unnamed connection is refused.
5. Runs queue to a single `SessionRunner` worker calling `ProcessInput` and posting frames back; its token is read by value so `cancel` reaches an in-flight turn. Schema, REST routes and refusal statuses are in [web/api.md](web/api.md).
6. On Ctrl+C the acceptor closes, `io_context` stops (aborting pending I/O), the runner stops, and `Runtime::Shutdown()` persists the session.

### Upstream timeouts

An upstream chat request uses separate budgets for connecting, writing the request, waiting for headers and waiting for body bytes; the body budget is idle time, not total turn time. A timed-out request gets one fresh attempt, so one stalled turn cannot multiply the body deadline across the general retry count. The retry set and backoff are in [providers.md](providers.md#retries-and-deadlines); the deadline names the operation that missed it in [errors.md](errors.md).

### Cancellation contract

A turn is steered by tokens, never by a process-wide flag, so two turns in one process cannot stop each other.

| Channel | Scope | Effect |
| :------ | :---- | :----- |
| `cancel` | the turn, a running command included | The turn ends, the reply keeps what already arrived, and every tool call it never ran is sealed as interrupted |
| shutdown | the process | Every turn in flight is abandoned, and its partial reply is not persisted |

A command is not stopped on its own: the composer's one button ends the turn it belongs to. Sealing appends a `tool` node with `kCancelledReceipt` after the interrupted assistant node, making it the leaf so the next request carries it; a command killed by the turn's token reports `kCommandStoppedReceipt`. `HasUnfinishedToolCalls()` counts only `kPending`, so sealed calls do not block `/rewind`.

`platform::ShutdownRequested()` is process exit, never cleared once set, and **not** a turn's cancel token; `platform::ShutdownToken()` exposes it as a `CancellationToken`. The Web stop sends a turn-scoped `cancel` via `SessionRunner::CancelTurn()` ([web/api.md](web/api.md)). A cancelled turn keeps its partial reply and seals unrun calls because the session goes on; a shutdown persists neither.

### HTTP handler contract

`DispatchHttpRequest` (`src/serve/serve_http_routes.cpp`) finds the route row, checks `Admit`, parses the body once, takes `io_mutex`, wraps the handler's return in the row's envelope, and maps a thrown `std::system_error` via `status_for(e.code())`.

A handler computes and returns against `Call` (runtime plus connection facts: remote address, whether it is local, bound port) rather than reaching for the socket, so the audience rule lives in one place:

```cpp
boost::json::value HandleApiRewind(Call& call, const boost::json::value& body);
```

Each route row declares `Route::key` (envelope member such as `messages`, `agents`, `servers`; empty means the handler's object is the answer) and `Route::audience` with no default — adding a route requires deciding who may read it. The dispatcher adds `success`, runs every handler under `io_mutex`, and maps exceptions by code: `400` caller fault, `502` provider failure, `501` unsupported route; audience refusal is `403` before the handler runs.

### Static page serving

Page resolution and the served-file allowlist are in [web/ui.md](web/ui.md).

### Single-session auto-persistence

`Runtime` holds one `current_session_`, loaded from `<workspace>/.pu/session.json` on `Initialize()` and saved after each `ProcessInput()` and on `Shutdown()`; there is no manual save/load/list/export. `<workspace>` is the directory `-C` names (or cwd); logs go to `<workspace>/.pu/logs/` unless `PU_HOME` moves them, with a per-process log directory so two processes never rotate the same file. [configuration.md](configuration.md#environment-variables) owns both paths.

`schema_version` sits beside `conversation` and `session_spec`; an unsupported version is discarded with a reason, not read best-effort. The system prompt is never stored: it comes from `agents.json` each start and is injected ahead of history (or folded into the protocol's designated field, as Anthropic does).

Sibling files/fields of `conversation`:

- `usage` — keyed by assistant node, with token counts, reported credit, provider-call count, duration and the answering `binding` (agent, product, protocol, address, model). Visible to the page, never sent to a model or rendered by `History()`; rewound or `/clear`ed turns lose their entry on the next save.
- `conversation_ids` — upstream continuation ids keyed by product, protocol, model and address; expired after seven days and cleared by `/clear`.
- `session_spec` — active agent and any `/reasoning` override. Model binding fields come from `agents.json` on each start; `/model-binding <type> <model>` adopts the configured model without taking a key (keys belong in `agents.json` via environment variables). A restart resumes the named agent, or the file's own agent with a report if that name is gone.

`conversation.history` holds `nodes` (id, UTC timestamp, parent, one role payload) and `leaf` (current position); ids are independent of position, so rewind and branching need no rewrite. `/rewind` moves `leaf` without deleting; the next append drops unreachable nodes. A payload's `content` holds text and picture/file attachment blocks; an assistant payload's `output_blocks` holds text, reasoning and tool calls as peers, with provider `signature` on reasoning ([providers.md](providers.md)). An attachment block names a pager buffer in `source` and holds no bytes, and the runtime gives the projection an id-to-bytes lookup so `pu_llm` never learns what a buffer is.

**Attachments.** `pu ask --image`, `pu chat --file` and `read_file` all call `Pager::Attach`, storing bytes under `retain_payload_bytes` and refusing anything over `max_payload_bytes` on attach; `Buffer::IsPayload()` keeps payloads out of line indexes, and each provider encodes the bytes for its own protocol.

A tool call is `pending`, `completed`, or `interrupted`. Cancelling seals the leaf by turning every `pending` call `interrupted` with a receipt node rendered as `role: "tool"` next request; only `pending` counts as unfinished, so sealed calls unblock `/rewind` and agent switches. Storage, the session file and `/api/history` all use `pending`/`completed`/`interrupted` ([`message.hpp`](../include/pu/session/message.hpp), [`graph.cpp`](../src/session/graph.cpp)); `running` is transcript-only live state.

### The request path

```
User Input
    │
    ▼
Runtime.ProcessInput(input, ...)
    │
    ├── Is command? ──► CommandRouter ──► Session mutation
    │
    └── Is message? ──► Session.CreateProvider()
                         │
                         ▼
                       Executor.ExecuteAsync()     (session-state-free)
                         │
                         ├── Inject system context into chat history
                         ├── Read the Conversation
                         ├── LLMProvider.ChatAsync()
                         ├── Toolbox.ExecuteTool() → JSON response
                         ├── Store the tool result in the Conversation
                         ├── Repeat tool loop if tool calls present
                         └── Return final response
                         │
                         ▼
                       Session::Serialize() → session.json
```

`LLMProvider::ChatAsync` is the turn entry point. `Chat` is the synchronous probe path used by `models`; a provider implements both, and test doubles that answer without I/O use an explicit `SyncLLM` adapter.

Each stored node is rendered into one `ChatMessage` on the way out ([`request.hpp`](../include/pu/session/request.hpp)), which is the view a provider requires. That makes `ChatMessage` a compatibility view rather than a place to grow: a new context feature belongs to `MessageNode` ([`message.hpp`](../include/pu/session/message.hpp)), which owns what a turn is. An assistant message reads its text only from `output_blocks`; the `content` list is the body of a user, system or tool message.

### A model that refuses a sampling key

A sampling key belongs to the model, not to the model binding: the model binding carries the value the reader chose, and a model may fix one of them and refuse the rest. NVIDIA's `moonshotai/kimi-k3.1-pro` fixes `top_p` at 0.95 and answers `400` for any other value. The native refusals are in [design/reasoning-effort-fieldnotes.md](design/reasoning-effort-fieldnotes.md#sampling-keys-a-model-fixes).

The catalogue says nothing about it -- the model entry carries the window and the modalities, and no sampling key -- so the refusal is the only place the fact is readable. When a provider answers `400` and the message names one of the keys the request carried, the turn is replayed without that key and the reader is told which key and why. The key stays out for the rest of the turn.

A refusal that names no key, or two, is a refusal: the build does not guess which value the model wanted changed.

### Tool execution

A tool runs as a child process in its own process group, and answers with stdout and stderr merged into one stream: the result carries a single output field, not two that would sometimes be empty. A stop kills the group and a stop token is honored while the stream is being read, so a quiet command is still interrupted. The shapes that follow from that — why the group, why not `popen`, why the read is a poll tick — are in `src/core/process.cpp`, beside the code.

**`read_file`.** The tool that lets a model open a file into its own conversation, which is how a turn sees a picture without being told about one. It resolves the path against the sandbox root and refuses one that lands outside it, then splits by media type: a picture is stored with `Pager::Attach` and the receipt names the buffer, a text file goes through the same store `execute_bash` writes to and comes back one page at a time, and anything else is refused with a pointer to `execute_bash` rather than guessed at. Which tools an agent has is its `tools` list ([configuration.md](configuration.md)).

### Delegation

`ask_dir` is the one tool that runs a turn rather than a command, and the only place a `Runtime` is built by another `Runtime`. `Runtime::Delegate()` constructs a second instance, points its `workspace_root_` at the target directory, marks it `ephemeral_` and `delegated_`, initializes it and calls `ProcessInput` — the same path the user's own turn takes, so the child gets the same executor, tool loop and receipts. It is a second loop, not a special case of one. A workspace that has not said yes is never built: `Initialize` refuses a delegated `Runtime` whose own file does not declare `delegation: "open"`, so the child's file decides whether it can be called at all.

**One hop, by construction.** `RegisterBuiltinTools()` registers `ask_dir` only when `config::EnablesTool(agent, "ask_dir") && !delegated_`, so no visited-directory list is needed. The target directory must already carry its own `.pu/agents.json` (which decides the child's sandbox, approval patterns and model; a named delegate must resolve to a child directory naming the same agent). See [limitations.md](limitations.md#delegation) for the consequences.

**Stop and deadline cross the boundary.** `Delegation` carries the asking turn's `cancel_token` and a `timeout` (`AskDirTool` supplies `kDelegatedTurnBudget`, ten minutes; zero uses the platform default). `Runtime::StopRequested()` folds the token, deadline and `platform::ShutdownRequested()` into one question that `Executor` checks via `SetStopCheck()` at each round and before each tool call. `ProcessInput` injects the current token into `AskDirTool` per turn because `Toolbox` outlives a turn. `DelegationResult` carries answer, error, usage and a `stopped` flag distinguishing a stop from a fault, so neither is reported as `has_error`.

### The tool loop

The tool loop holds no session state (`main()` injects its collaborators) and runs once per turn: read the `Conversation`, inject system context, call the provider, execute any tool calls through `Toolbox`, store each structured result verbatim, and repeat until the reply carries no call.

**Shape of a turn.** `Execute` takes the caller's inputs once and packs them into a `Turn` — provider, toolbox, callbacks, and the two cancel tokens — so the three steps below each take that one argument instead of re-threading a seven-parameter signature:

| Step | Does |
| :--- | :--- |
| `ExecuteAsync` | Owns the one turn loop for both entry points. `Execute` is a blocking adapter over it for CLI callers. |
| `CallProviderAsync` | Builds the request path from the `Conversation`, streams the reply, and reports usage. Owns the only `try`/`catch` around a provider call, including the distinction between a cancelled call and a failed one. |
| `RunToolCallsAsync` | Resolves the tool context once, then per call runs the tool, reports it to the callbacks, and stores the result verbatim. |

**Tool context lifetimes.** `ToolContext` holds raw pointers into values that must outlive the tool call, so the `Control` and `Approval` structs it points at are `Executor` members filled in by `BuildToolContext`, not locals. `Control` is present only when the caller supplied a stop token — the CLI has no channel to stop a command, so its pointer stays null there.

**System prompt.** `Executor` sends only the agent's configured `system_prompt` with identity folded in by `config::ComposeSystemPrompt`; no generated environment, policy or kernel preamble. `BashTool::Description()` names the host OS; security policy is execution state enforced by tools and reported in refusal receipts.

**Tool guidance travels with the tool.** Rules live in each enabled tool's `Description()`, sent by `Toolbox::ToolDefinitions()`, so disabled tools send no guidance and the model learns sandbox constraints from refusal receipts rather than a repeated preamble.

**Structured tool output.** Tools return the JSON envelope in `src/tools/tool.hpp` (`success`, `blocked`, `output`, `error`, `exit_code`, `refusal`; `tools::Refusal` says retryable vs configuration error). The executor stores it verbatim, reads `output`/`error` only for callbacks, and returns the same envelope for an absent tool. `execute_bash` returns one page backed by the runtime-owned pager ([paging.md](paging.md)), so cursors outlive toolbox rebuilds; `forbidden_patterns` is enforced at tool execution ([configuration.md](configuration.md#agentsjson)).

### Paging and the request view

`BuildRequestPath` reads the graph and writes the message list. Nothing it does is stored: a rewind, a reload or a second reader sees the graph as it was, which is what lets the tiers apply to the same transcript without any of them being a fact about it. The tiers are applied per node, monotone — a decision may only move a message down, never back up:

| Tier | What survives | Enters when |
|---|---|---|
| live | the whole text | newest run for its source, or a page read deliberately after |
| receipt | verdict, `page`, `buffer`, `extent`, `superseded_by` | a newer run of the same source was read |
| tombstone | `success`, `blocked`, `error`, `refusal`, `stored`, `buffer.{id,source}`, `elided` — no cursor | it is a superseded receipt and more than the newest six receipts are |

Neither tier removes a message. A receipt keeps its place and loses only its text and the cursor into it, which is what keeps every `tool_calls[].id` beside the `tool_call_id` that answers it — a `tool` message whose `tool_call_id` names no call is rejected by every provider. The transcript that reaches the model is the transcript that was stored, in the same order and at the same length.

The entry condition is a count, not a size: a byte count cannot be turned into tokens without the model's tokenizer, so a threshold expressed in bytes is a number nobody can check against the window it is meant to protect. Six is not a tuned number either; it is the length of a plan-and-verify cycle, and the cost of being wrong is one round of rereading.

**No history is compressed here.** Overlong transcripts are not trimmed; the caller keeps context within the window by delegating work so the bulk never enters this conversation.

---

### MCP servers

```
McpClient            handshake, ListTools, CallTool
    │
JsonRpcClient        JSON-RPC 2.0: request/response, a promise per id
    │
Transport            Start / Stop / WriteLine
    │
    ├── StdioTransport   a child process's stdio, one line of JSON per message
    └── HttpTransport    BeastHttpClient POST, line-delimited responses
```

Servers are configured per-agent via `mcp_servers`, and a list may hold any number: each is started as its own client and its tools are registered under the `mcp.<server>.` prefix. `McpClient::Connect()` picks the transport — a non-empty `url` selects `HttpTransport`, otherwise a stdio child is spawned, on both POSIX (`fork`/`execvp`) and Windows (`CreateProcess`). `Runtime::RebuildToolbox` starts the active agent's servers, performs the handshake and lists tools. A server reached over HTTP keeps the session it names: the `Mcp-Session-Id` its initialize answer carries is echoed on every request that follows, beside `MCP-Protocol-Version`, and the handshake declares 2025-06-18 -- the version the streamable transport already speaks. The GET stream a server may open for its own notifications and requests is not read: a tool call is one request and its response, and nothing yet needs the server's own voice.

**How MCP and `tools` meet.** The two libraries are siblings with no edge between them: `pu_tools` states what a turn may call and `pu_mcp` states how a server is reached, and neither has a reason to know the other exists. The join is `runtime::McpTool` ([`mcp_tool.hpp`](../src/runtime/mcp_tool.hpp)), a `Tool` whose body is one `CallTool` — written as a member of either library, that library would link the other for no reason but this file. `RegisterMcpTools()` wraps each `ToolDefinition` from `ListTools()` in an `McpTool` and registers it in the same `Toolbox` as `bash` and `edit`, so a turn calls both through one interface and the model tells them apart only by the name prefix. The one asymmetry worth knowing: an approval pattern names a builtin by name, so an MCP tool is not gated by it — its reach is whatever the server declares.

### Stopping an MCP server

Closing a pipe does not wake a blocked `read()`, so the stdio reader polls with a deadline and a stop flag. `Stop()` sets the flag, closes the child's stdin, joins the reader, then signals the child with a bounded wait before killing it.

---

## Streaming

### HTTP streaming

A provider's SSE body is read header-first in bounded pieces by `BeastHttpClient::StreamRequestAsync`, each handed to the line parser as it lands; `StreamRequest` is a blocking adapter over the same coroutine. Error bodies are collected whole so their message is readable.

### WebSocket streaming

Chat runs exclusively over the `/ws` WebSocket. A run message is queued to the `SessionRunner`, whose single worker starts `ProcessInput`; its `OutputCallback` receives one ordered event stream for text, reasoning, and tools. The runner maps those events to WebSocket frames in the same order the provider emitted them. Commands and non-streaming endpoints deliver their full text as a single chunk frame. The frame schema is owned by [web/api.md](web/api.md) and implemented by `web/stream/ws.js`.

The read loop is what an asynchronous stream buys: a connection parked in a synchronous read cannot be woken by closing its socket, so a shutdown would wait on a client that will never speak again. Here the run happens on the runner's own thread and the stream belongs to the strand, so shutdown stops the `io_context` and every read returns at once.

Page modules, script load order and static page resolution are owned by [web/ui.md](web/ui.md).

---

### Responses API remote state

Implemented. The handle is memory, not transcript. The local session is the conversation's source of truth.

A `responses` route may continue from the server's state: the handle one round earns is the next round's prefix, so a turn sends `previous_response_id` and only the input that follows the last assistant item. `instructions` is sent every turn — the system prompt is agent configuration, not remote state.

- `Session` holds one `Continuation` — the `response_id` and the endpoint fingerprint it answers for. Never serialized; a restart replays.
- `Runtime` hands the slot to a turn only when the route's `server_state` capability is set. A route may override the protocol default, as `nim/responses` does, and `Runtime` clears the slot on endpoint switch, agent switch, and rewind.
- `Executor` offers the handle when the fingerprint names the endpoint in force, and stores each reply's `response_id` back. A failed round clears it.
- `ResponsesProvider` is the only code that reads or writes the field on the wire.

A product that refuses the handle — expired, or never implemented — costs one attempt: the provider replays the local history whole, and the reply earned that way earns no handle. Whether a failure counts as a refusal of the handle is the product's own rule, carried by its `RouteAdapter::RefusesContinuation`: the generic streaming layer asks the route rather than guessing from any `system_error`. `remote_state_refused` on `ChatResult` / `ExecutionResult` is the resulting protocol-neutral telemetry, not a NIM-only flag.

| Product | `previous_response_id` | Behavior |
|---|---|---|
| openai | yes | The protocol's own; state is stored server-side |
| nim | no | 501 `previous_response_id is not supported`; the route declares `server_state = false` and never sends the handle. A model the product does not route there answers 404 |
| deepseek | no | The field is accepted but ignored and the reply carries `previous_response_id: null`; the route declares `server_state = false` and never sends the handle |
| workbuddy | — | No route declares either protocol for this product; the declared route is chat completions |
| others | — | The protocol has no such field |

## Toolbox & MCP lifecycle

 ```
 RebuildToolbox(agent)
   ├─ DisconnectMcpServers(mcp_clients_)
   ├─ ConnectMcpServers(agent.mcp_servers) // one client per server that answered
   ├─ toolbox_.Clear()
   ├─ RegisterBuiltinTools()
   ├─ RegisterMcpTools()                   // ListTools() → register mcp.<server>.<tool>
   └─ executor_->SetSecurityPolicy(agent.security)
  ```

`Runtime` owns `mcp_clients_`, while `pu::mcp` provides `ConnectMcpServer`, `ConnectMcpServers` and `DisconnectMcpServers`; `McpClient::ServerName()` pairs each tool with its server. `Toolbox` is an in-place value member of `Runtime` (one address for the process lifetime), passed by reference to `Executor`. `Toolbox::RegisterTool` returns `false` for an empty name or null tool, so the caller decides. `McpTool` holds its client via `shared_ptr`, so disconnect order is tidiness rather than correctness.

---

