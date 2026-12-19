# Runtime, lifecycle, and cancellation

How one `Runtime` instance is built, kept alive, stopped, and shared between the command line and `pu serve`. This is the half of the system a *maintainer* has to hold in their head: the lifecycle, the cancellation contract, the tool loop and the stream.

The split is a reading aid, not a boundary: every claim below is still about the same binary, and a change that moves work between `Runtime` and `Executor` belongs in both files' vocabularies.


## Runtime Lifecycle & Dependency Injection

`Runtime` is not a singleton. `main()` constructs a single instance and owns every major collaborator as a `unique_ptr` member:

```
main()
 ├─ pu::Runtime runtime;
 ├─ RunAsk / RunChat(runtime)
 └─ catch (std::exception&) → friendly message
```

Key responsibilities:

- `Initialize(config_path)` — loads `agents.json` (from `./.pu/` or `~/.pu/`), creates `AgentManager`, `Executor`, `CommandRouter`, builds the default toolbox, then restores the single session from `<workspace>/.pu/session.json` if present.
- `ProcessInput(input, ...)` — routes either to `CommandRouter` (commands) or to `Executor` (messages), then saves the session.
- `Shutdown()` — saves the single session to `<workspace>/.pu/session.json`.
- `SwitchAgent(agent)` — updates the active agent and rebuilds the toolbox.

### Web server lifecycle

`pu serve` runs the same `Runtime` instance behind a Boost.Beast front-end (`serve::RunServer` in `src/serve/serve_server.cpp`), on the address and port that the command line, the environment, or the workspace's own `serve` block names:

1. `Runtime::Initialize()` loads `agents.json` and restores the session, then the server mounts the static `web/` UI and registers the HTTP routes.
2. The port it bound is read back from the acceptor rather than taken from the request, so a server started on port `0` still knows its own address. `/api/session` reports the bound port and the workspace label to the page; there is no local server registry.
3. An Asio `io_context` drives the `tcp::acceptor` on its own thread, with `reuse_address` set before the bind so a restart can take a port a just-closed server left connections in `TIME_WAIT` on.
4. Each accepted connection is dispatched on a strand of its own. A plain HTTP request is read, dispatched to the static/REST routes, and answered on that strand, and the connection ends with the response. Both the read and the write are asynchronous: a socket parked in a blocking read would hold the one thread the whole server runs on, so a browser's idle preconnect would stall every other page until it gave up. The request line and headers get a 30s deadline, and a connection that sends none is dropped. A WebSocket upgrade on `/ws` is handed to a `WebSocketConnection`, whose I/O is asynchronous from there on.
5. A second upgrade while a page is attached is answered with a `busy` frame and closed: one session, one page. Claiming the session happens when the upgrade is accepted, not when the first run arrives, so the refusal reaches the caller before its socket goes. The page names itself with `?client=` on the upgrade, and the claim is compared by that name: the same tab reconnecting takes the session back and the socket it left behind is closed from its own strand, while another tab is refused. Without a name, every connection is a page of its own.
6. A run is queued to a single `SessionRunner` worker, which runs `ProcessInput` and posts each frame back through the connection. The runner holds only the token that steers the turn; the worker reads it by value, so a `cancel` on the strand reaches a turn in flight without waiting for it. The message schema, the REST route table, and the status each refusal carries are in [web/api.md](web/api.md).
7. On Ctrl+C the acceptor is closed, the `io_context` is stopped — which aborts every pending read and write, so no connection thread is left blocked — the runner is stopped, the server removes its line from the registry, and `Runtime::Shutdown()` persists the session.

### Upstream timeouts

An upstream chat request uses separate budgets for connecting, writing the request, waiting for response headers and waiting for response-body bytes. The body budget is idle time rather than total turn time: a stream that keeps producing bytes is not cut off by a total-duration timer. A timed-out request gets one fresh attempt, so one stalled turn cannot multiply the body deadline across the general retry count.

### Cancellation contract

A turn is steered by tokens, never by a process-wide flag, so two turns in one process cannot stop each other.

| Channel | Scope | Effect |
| :------ | :---- | :----- |
| `cancel` | the turn, a running command included | The turn ends, the reply keeps what already arrived, and every tool call it never ran is sealed as interrupted |
| shutdown | the process | Every turn in flight is abandoned, and its partial reply is not persisted |

A command is not stopped on its own: the composer has one button, and it ends the turn the command belongs to. A sealed call appends a `tool` node carrying `kCancelledReceipt`, which tells the model the turn is over and that it should wait for the user rather than resume on its own. A command killed by the turn's own token still reports `kCommandStoppedReceipt`, which tells the model the process died rather than answered.

The sealed receipts belong to the turn's chain, so the next request carries them. They are appended after the interrupted assistant node and become the leaf, which is what puts them in `Chain()`. This does not block a rewind — `HasUnfinishedToolCalls()` counts only `kPending`, and a sealed call is `kInterrupted`.

`platform::ShutdownRequested()` answers "has this process been asked to exit", and it is the one signal that is **not** a turn's cancel token. The signal handler sets it, and it is never cleared while the process lives — a process on its way out does not start another turn. The Web page's stop sends a turn-scoped `cancel` frame instead: `SessionRunner::CancelTurn()` sets the current turn's token and leaves the session alive. The wire contract is in [web/api.md](web/api.md). `platform::ShutdownToken()` exposes the process-shutdown fact as a `CancelToken` for the call sites that take one, and the two cannot disagree because the token is the storage and the accessor only reads it.

Treating shutdown as a cancel is what a caller must not do: a cancelled turn keeps its partial reply and seals its unrun tool calls, because the session goes on; a shutdown persists neither, because it does not.

### HTTP handler contract

`DispatchHttpRequest` (`src/serve/serve_http_routes.cpp`) does all the work a handler should not have to: it finds the row for the request, asks `Admit` whether this caller may read it, parses the body once for routes that take one, takes the `io_mutex` for the duration of the call, wraps whatever the handler returned in the envelope that row names, and turns a thrown `std::system_error` into the status that names whose fault it is, by asking `status_for(e.code())`.

A handler therefore only computes and returns, against a `Call` rather than a `Runtime`:

```cpp
boost::json::value HandleApiRewind(Call& call, const boost::json::value& body);
```

`Call` carries the runtime, plus the facts that belong to the connection rather than to the session: the address the request arrived from, whether that address is this machine's, and the port this server answers on. A handler that had to reach for the socket to learn any of those would be a second place for the audience rule to live.

One envelope, declared per row. `Route::key` names the member a payload is filed under (`messages`, `agents`, `servers`), and an empty key means the handler's own object is the answer; either way `success` is added by the dispatcher. The protocol format is read off the route table instead of being reassembled by hand in every handler, and a new listing cannot invent a fourth shape.

`Route::audience` is the other column that matters, and it has no default: adding a route means answering who may read it. That is what makes a route answering this machine's directories impossible to add as one that answers the network by omission.

The status the exception maps to is the one that names whose fault it is, and it comes from the code the failure carries rather than from a type: a request the caller can fix is `400`, a provider that refused or could not be reached is `502`, a route this build has no support for is `501`. The audience refusals are separate and are answered before the handler runs: `403` for an address the route does not answer. Every route this server answers is answered under `io_mutex`, since every one of them reads or changes the session.

### Static page serving

Page resolution and the served-file allowlist are in [web/ui.md](web/ui.md).

### Single-session auto-persistence

`Runtime` holds one `current_session_`, loaded from `<workspace>/.pu/session.json` on `Initialize()` and written back after every `ProcessInput()` and on `Shutdown()`. There is no manual save, load, list or export.

The two paths are `<workspace>/.pu/session.json` and `<workspace>/.pu/logs/`, where `<workspace>` is the directory the run is about: the one `-C` names, and the directory `pu` was started in when it names none. Logs are the only thing `PU_HOME` moves, and their directory is per process so two processes in one workspace never rotate the same file; the environment table in [configuration.md](configuration.md#environment-variables) owns both paths.

The file carries `schema_version` beside `conversation` and `session_spec`, and a file stamped with a version this build does not accept is discarded rather than read best-effort: `pu` reports the reason and starts a fresh conversation. The integer is a monotonic session-format revision, not the project version; it is cheap to keep and prevents an older file with the same revision number from being mistaken for the current shape. The session file contains no system prompt — the prompt is configuration and is read from `agents.json` on every start. Because it is read on every start rather than carried in the conversation, each turn rebuilds it and puts it in front of the history it sends; a protocol that keeps it somewhere else on the wire, as Anthropic does, folds it into that place from the same message, so the two cannot disagree.

**What each turn cost is kept beside the conversation, not inside it.** `usage` is a sibling of `conversation` in the file, keyed by the assistant node the turn produced: prompt, completion and cached tokens, the credit the product priced it at, how many provider calls the turn took, how long the turn took, and the binding that answered: agent, product, protocol, address and model. The binding is stored as one `binding` object beside the turn usage, so a later peer conversation can tell which agent and backend produced the turn without reading the workspace's current configuration. A model never reads it, `History()` never renders it, and a page draws it next to the reply rather than as part of it — which is why it is not a field of `AssistantPayload`. It is kept because it is the only record that an optimization changed anything: a prompt edited so the cache stops hitting, or a model swapped for one that costs three times as much, shows up here and nowhere else. The key is absent from every file written before it existed, and absent is read as "nothing was recorded" rather than as a version this build cannot load. A turn that has left the chain — a rewound turn, `/clear` — takes its entry with it on the next save.

**Upstream conversation ids are session state, not configuration.** `conversation_ids` is a sibling of the conversation, keyed by product, protocol, model and address. Only a route whose per-turn headers carry a conversation id uses it; the same endpoint and model reuse its id across turns and restarts, while a changed key starts a new one. An unused id expires after seven days, and `/clear` clears the map with the history.

`session_spec` names the agent and carries the session's own reasoning control when `/reasoning` set one. Model binding fields are read from `agents.json` on each start, so editing the configuration takes effect without touching the session. `/model-binding <type> <model>` adopts the model named by the file, so the model binding a session reports and the agent it names are always the same answer. It takes no key: a key typed at the prompt is written into the scrollback, so a model binding that needs one is named in `agents.json`, where it can come from the environment. A restart resumes the agent the session names; a name the file no longer carries is reported and the file's own agent is used, since a file describes exactly one.

The conversation is a chain: `conversation.history` holds `nodes`, each with its id, timestamp, its parent and one role payload, plus the `leaf` that marks the current position. A node's timestamp is the UTC moment the message entered the chain; a message that names none is stamped as it is appended. A payload's `content` is a list of blocks — text, and a picture or a file the message carries. An assistant payload stores the model's own ordered stream in `output_blocks`, where text, reasoning and tool calls are peers and a reasoning block keeps the provider's `signature` (see [providers.md](providers.md)). An attachment block names a pager buffer in `source` and holds no bytes: the store is what knows whether a payload is still there, and what a provider is sent is that buffer's bytes encoded for the protocol it asks for.

**Attachments.** Picture bytes reach the conversation one way: `pu ask --image`, `pu chat --file`, or the model calling `read_file`. All three hand the bytes to `Pager::Attach`, which stores them under `retain_payload_bytes` and refuses anything over `max_payload_bytes` at the moment it is attached rather than one round later. A stored payload is never paged — `Buffer::IsPayload()` is what keeps a picture out of a line index — and its id is the only thing the transcript keeps. The runtime hands the projection a lookup that turns an id into bytes, so `pu_llm` never learns what a buffer is; each provider's own encoding runs over those bytes for the protocol it speaks, because data URLs, Anthropic `base64` blocks and Ollama's `images` array do not agree on what an attachment looks like.

A node's id is its own, not a position: the earlier `id = size() + 1` scheme made a rewind representable only by rewriting the file, and a branch not at all.

`/rewind` moves the `leaf` back and removes nothing, so the turns after it stay in the file until something replaces them. The append that follows drops whatever the new leaf cannot reach, so a replaced turn leaves nothing behind and the store ends up holding exactly the chain the view shows.

A tool call has three states: `pending` while it has not been answered, `completed` once a receipt answers it, and `interrupted` when the turn that requested it was cancelled before the call ran. Cancelling seals the leaf: every call still `pending` becomes `interrupted` and gains a receipt recording that it never ran. Those receipts are chain nodes like any other, so the next request renders them to the model as `role: "tool"` messages. Only a `pending` call counts as unfinished, so a sealed turn stops blocking `/rewind` and a switch of agent while a call that may still be running goes on blocking both. Whether a receipt records a result or an interruption, its presence is what keeps each tool call paired with an answer, which is what the request path is rebuilt from.

Three vocabularies name these states, and they are not interchangeable. Storage and the session file use `pending` / `completed` / `interrupted` ([`message.hpp`](../include/pu/session/message.hpp), [`graph.cpp`](../src/session/graph.cpp)). `/api/history` renames `completed` to `done` for the Web UI, so a client sees `pending` / `done` / `interrupted`. The transcript additionally shows `running`, which is live-only state and is never written to a session.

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
                       Executor.Execute()          (session-state-free)
                         │
                         ├── Inject system context into chat history
                         ├── Read the Conversation
                         ├── LLMProvider.Chat()
                         ├── Toolbox.ExecuteTool() → JSON response
                         ├── Store the tool result in the Conversation
                         ├── Repeat tool loop if tool calls present
                         └── Return final response
                         │
                         ▼
                       Session::Serialize() → session.json
```

Each stored node is rendered into one `ChatMessage` on the way out ([`request.hpp`](../include/pu/session/request.hpp)), which is the view a provider requires. That makes `ChatMessage` a compatibility view rather than a place to grow: a new context feature belongs to `MessageNode` ([`message.hpp`](../include/pu/session/message.hpp)), which owns what a turn is. An assistant message reads its text only from `output_blocks`; the `content` list is the body of a user, system or tool message.

### A model that refuses a sampling key

A sampling key belongs to the model, not to the model binding: the model binding carries the value the reader chose, and a model may fix one of them and refuse the rest. NVIDIA's `moonshotai/kimi-k3.1-pro` fixes `top_p` at 0.95 and answers `400` for any other value. What was measured is in [design/sampling-refusal.md](design/sampling-refusal.md).

The catalogue says nothing about it -- the model entry carries the window and the modalities, and no sampling key -- so the refusal is the only place the fact is readable. When a provider answers `400` and the message names one of the keys the request carried, the turn is replayed without that key and the reader is told which key and why. The key stays out for the rest of the turn.

A refusal that names no key, or two, is a refusal: the build does not guess which value the model wanted changed.

### Tool execution

A tool runs as a child process in its own process group, and answers with stdout and stderr merged into one stream: the result carries a single output field, not two that would sometimes be empty. A stop kills the group and a stop token is honored while the stream is being read, so a quiet command is still interrupted. The shapes that follow from that — why the group, why not `popen`, why the read is a poll tick — are in `src/core/process.cpp`, beside the code.

**`read_file`.** The tool that lets a model open a file into its own conversation, which is how a turn sees a picture without being told about one. It resolves the path against the sandbox root and refuses one that lands outside it, then splits by media type: a picture is stored with `Pager::Attach` and the receipt names the buffer, a text file goes through the same store `execute_bash` writes to and comes back one page at a time, and anything else is refused with a pointer to `execute_bash` rather than guessed at. Which tools an agent has is its `tools` list ([configuration.md](configuration.md)).

### Delegation

`ask_dir` is the one tool that runs a turn rather than a command, and the only place a `Runtime` is built by another `Runtime`. `Runtime::Delegate()` constructs a second instance, points its `workspace_root_` at the target directory, marks it `ephemeral_` and `delegated_`, initializes it and calls `ProcessInput` — the same path the user's own turn takes, so the child gets the same executor, tool loop and receipts. It is a second loop, not a special case of one. A workspace that has not said yes is never built: `Initialize` refuses a delegated `Runtime` whose own file does not declare `delegation: "open"`, so the child's file decides whether it can be called at all.

**One hop, by construction.** `RegisterBuiltinTools()` registers `ask_dir` only `if (config::EnablesTool(agent, "ask_dir") && !delegated_)`, so the child's toolbox has no way to delegate further. The rule is a fact about which toolbox was built rather than a counter a call could get wrong, and it is the only rule a chain needs: a last hop cannot come back round to a workspace it left, so nothing carries a list of visited directories. A directory target must already carry its own `.pu/agents.json` — nothing creates one — and that file, not the parent's, decides the child's sandbox, approval patterns and model, which is why a parent cannot widen or narrow its reach. A named delegate is resolved to the child directory of that name, and the child's file must name the same agent.

**Stop and deadline cross the boundary.** The `Delegation` carries `cancel_token` (the asking turn's own, handed down rather than copied, so one button stops both) and `timeout` (a ceiling on the whole child; zero means the asking turn's platform default). `AskDirTool` supplies the ceiling — `kDelegatedTurnBudget`, ten minutes, generous because a sub-agent reading a repository is doing the work it was asked for. A ceiling has no token to cancel and a process going down has none either, so `Runtime::StopRequested()` folds all three — the turn's token, its deadline and `platform::ShutdownRequested()` — into one question, which `Executor` asks through `SetStopCheck()` at the top of each round and again before each tool call. Both are needed: one alone buys a reply the user already stopped, or a tool call they will never read the result of.

The token is injected per turn rather than captured: a `Toolbox` outlives a turn, but the serve loop makes a new token per request, so `ProcessInput` hands the current one to `AskDirTool::SetCancelToken()` before the loop starts.

**What comes back.** `DelegationResult` carries the child's answer, error, usage and a `stopped` flag that separates a stop from a fault, so neither is reported to the parent model as `has_error`: a stopped child and one that outlived its deadline are both results it can read and act on, rather than a broken child.

### The tool loop

The tool loop holds no session state (`main()` injects its collaborators) and runs once per turn: read the `Conversation`, inject system context, call the provider, execute any tool calls through `Toolbox`, store each structured result verbatim, and repeat until the reply carries no call.

**Shape of a turn.** `Execute` takes the caller's inputs once and packs them into a `Turn` — provider, toolbox, callbacks, and the two cancel tokens — so the three steps below each take that one argument instead of re-threading a seven-parameter signature:

| Step | Does |
| :--- | :--- |
| `CallProvider` | Builds the request path from the `Conversation`, streams the reply, and reports usage. Owns the only `try`/`catch` around a provider call, including the distinction between a cancelled call and a failed one. |
| `RunToolCalls` | Resolves the tool context once, then per call runs the tool, reports it to the callbacks, and stores the result verbatim. |
| `RunToolLoop` | Iterates the two above until a reply carries no call, and is the only place the iteration cap and the "empty reply" failure are decided. |

**Tool context lifetimes.** `ToolContext` holds raw pointers into values that must outlive the tool call, so the `Control` and `Approval` structs it points at are `Executor` members filled in by `BuildToolContext`, not locals. `Control` is present only when the caller supplied a stop token — the CLI has no channel to stop a command, so its pointer stays null there.

**System prompt.** `Executor` sends only the agent's configured `system_prompt`, with its identity folded in by `config::ComposeSystemPrompt` when `Runtime::RebuildToolbox` builds the toolbox. There is no generated environment, policy, working-directory or kernel preamble. `BashTool::Description()` names the host OS when that tool is enabled; the security policy stays in the executor as execution state for `BuildToolContext`, enforced by the tools and reported in their refusal receipts rather than described on every turn.

**Tool guidance travels with the tool.** The rules the model needs to use a tool are not global system text: they live in that tool's `Description()`, which `Toolbox::ToolDefinitions()` sends as part of the definition. A tool that is not enabled is not sent, so its guidance is not sent either — the model reads paging rules only when `read_file` or `execute_bash` is present, delegation rules only when `ask_dir` is present, and that a command result carries its own exit code only beside `execute_bash`. The model learns a sandbox constraint when a tool refuses a call under that policy, rather than from a preamble it pays for on every request.

**Structured tool output.** Tools return JSON through the schema in `include/pu/tools/tool.hpp`: `success`, `blocked`, `output`, `error`, `exit_code`, and the `refusal` that names why the policy refused a call when one did. The header is the field set's one home — `tools::Refusal` beside it says which refusal a caller can retry and which is a configuration to fix. The executor stores the envelope verbatim so the model sees what the tool produced, and reads `output`/`error` out of it only for the tool callbacks. `Toolbox::ExecuteTool` answers with the same envelope when the named tool is absent, so callers never parse two shapes.

**Paged tool output.** `execute_bash` answers with one page of what the command printed. That shape is four nouns and a budget, in `include/pu/tools/paging.hpp`:

| Noun | What it is |
|---|---|
| `Buffer` | one run's output, indexed by line, immutable once stored |
| `Page` | a contiguous run of a buffer's lines, with the cursors either side |
| `Cursor` | `<buffer>:<line>` — where a page starts |
| `Pager` | the buffers a session can still read, and the `Budget` that decides |
| `Anchor` | where a read starts: `head`, `tail`, or a cursor |

`core::Run` (`include/pu/core/process.hpp`) produces the other half: the text, an `Extent` saying how much of the stream survived, and the verdict. Output and verdict are one value because only the reader of the stream knows both — a reader that looked away has to say the command was stopped, and an exit code means nothing without that. The budget lives in the `Pager` alone; the tool reads it from there, so a page size and a retention policy cannot disagree.

A cursor identifies its page by itself: it names the run, and the run knows its command, so paging does not restate the command. The store belongs to the runtime and is borrowed by the tool at construction, because `RebuildToolbox()` replaces every tool object on a model or agent switch and a cursor has to outlive that. What a page cannot reach is reported rather than hidden: `page` says where the page sits, `extent` says how much of the run survived, and `buffer` says which run it was.

The page's protocol form is paging's too, in both directions: `Envelope` writes the three scopes, `session::OriginOf` reads a receipt back, `session::SupersededReceipt` empties one. A writer in the tool and a reader in the session is how the two drift apart, and a receipt is only ever read by machinery that did not write it. The origin is read once, where the result enters the conversation (`ToolPayload::origin`), and stored with the node: a page's provenance is a fact about the text, and re-deriving it from the text on every turn is the same question asked for as long as the conversation lasts.

**One page per source.** A buffer carries two ids and an order: `id` names the run, `source` names the question — the command and the directory — so two runs of one command share a source, and `rank` says how late the run was. Both ids are computed from what produced the run rather than counted from one, because a counter starts over with the process: the source would make a resumed transcript read the new `s1` as the old `s1`, and the run id would make this process's first run the same run as the last one's. The run id carries the mark of the pager that wrote it, so a cursor written elsewhere — by an earlier process — finds nothing instead of a namesake. `BuildRequestPath` compares the `rank` a receipt carries: while it assembles a request it replaces the page of a run that the same source has since been run again to supersede, leaving the verdict, the `page` and the `extent` in place and naming the newer run in `superseded_by`. A page is only superseded by a newer run read *after* it, so a run's own pages stay (they are complementary, not successive) and so does a page the model paged back to. A pager opening a transcript continues the numbering past the highest rank it finds there (`ContinueRankingFrom`), so a run made after a restart is not ranked below every page the transcript already holds. The substitution lives in the projection, not in the graph, so a rewind or a reload still sees every page that was ever read, and the buffer it replaces is still stored — the receipt is a pointer, not a dead end.

**Forbidden patterns.** `forbidden_patterns` is enforced at the tool execution layer: a matching command is rejected with a JSON error. The policy fields live in [configuration.md](configuration.md#agentsjson).

### Paging and the request view

`BuildRequestPath` reads the graph and writes the message list. Nothing it does is stored: a rewind, a reload or a second reader sees the graph as it was, which is what lets the tiers apply to the same transcript without any of them being a fact about it. The tiers are applied per node, monotone — a decision may only move a message down, never back up:

| Tier | What survives | Enters when |
|---|---|---|
| live | the whole text | newest run for its source, or a page read deliberately after |
| receipt | verdict, `page`, `buffer`, `extent`, `superseded_by` | a newer run of the same source was read |
| tombstone | `success`, `blocked`, `error`, `refusal`, `stored`, `buffer.{id,source}`, `elided` — no cursor | it is a superseded receipt and more than the newest six receipts are |

Neither tier removes a message. A receipt keeps its place and loses only its text and the cursor into it, which is what keeps every `tool_calls[].id` beside the `tool_call_id` that answers it — a `tool` message whose `tool_call_id` names no call is rejected by every provider. The transcript that reaches the model is the transcript that was stored, in the same order and at the same length.

The entry condition is a count, not a size: a byte count cannot be turned into tokens without the model's tokenizer, so a threshold expressed in bytes is a number nobody can check against the window it is meant to protect. Six is not a tuned number either; it is the length of a plan-and-verify cycle, and the cost of being wrong is one round of rereading.

**No history is compressed here.** A transcript that grows past what a window holds is not shrunk by cutting turns out of it — the model is given the whole conversation it had. Keeping the context inside its window is a job for the caller, done by delegating work to another agent so the bulk of it never enters this conversation at all.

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

**How MCP and `tools` meet.** The two libraries are siblings with no edge between them: `pu_tools` states what a turn may call and `pu_mcp` states how a server is reached, and neither has a reason to know the other exists. The join is `runtime::McpTool` ([`mcp_tool.hpp`](../src/runtime/mcp_tool.hpp)), a `Tool` whose body is one `CallTool` — written as a member of either library, that library would link the other for no reason but this file. `RegisterMcpTools()` wraps each `ToolDefinition` from `ListTools()` in an `McpTool` and registers it in the same `Toolbox` as `bash` and `write_file`, so a turn calls both through one interface and the model tells them apart only by the name prefix. The one asymmetry worth knowing: an approval pattern names a builtin by name, so an MCP tool is not gated by it — its reach is whatever the server declares.

### Stopping an MCP server

A stdio server is a child process with three pipes, and stopping it is where a client most easily hangs itself. Closing the descriptor a reader is blocked on does **not** wake that read: the close succeeds, and the `read()` that already holds its own reference waits for a line the server may never send. So the reader waits on a poll with a deadline and checks its stop flag between waits, and `Stop()` sets that flag first, closes the child's stdin second (the end of its input, which most servers leave on), then joins.

The child itself is given a signal and a bounded wait, then killed. A server is not obliged to leave on its own, and a stop that hangs is worse than a process killed earlier than it liked.

---

## Streaming

### HTTP streaming

A provider's answer arrives as an SSE body the producer writes over the life of the request, and `BeastHttpClient::StreamResponse` reads it the way it is written: the header first, then the body in bounded pieces, each handed to the line parser as it lands. Reading the body to its end before parsing any of it collapses the stream into one delivery at the end, and every layer above is then streaming in name only — a page cannot show a reply growing, and a stop has nothing left to interrupt. The failure path is the exception: an error body is collected whole, because the message that says what went wrong is in it.

### WebSocket streaming

Chat runs exclusively over the `/ws` WebSocket. A run message is queued to the `SessionRunner`, whose single worker starts `ProcessInput`; its `OutputCallback` receives one ordered event stream for text, reasoning, and tools. The runner maps those events to WebSocket frames in the same order the provider emitted them. Commands and non-streaming endpoints deliver their full text as a single chunk frame. The frame schema is owned by [web/api.md](web/api.md) and implemented by `web/stream/ws.js`.

The read loop is what an asynchronous stream buys: a connection parked in a synchronous read cannot be woken by closing its socket, so a shutdown would wait on a client that will never speak again. Here the run happens on the runner's own thread and the stream belongs to the strand, so shutdown stops the `io_context` and every read returns at once.

A turn belongs to the client watching it. Closing the page or losing the socket ends it, and nothing of it is kept: what it had written is half an answer, and storing that would make the next request read it as the model's finished reply. The chat is therefore never driven by nobody, and a page that reloads mid-answer comes back to the conversation as the store has it — the question, and no reply to it. A `cancel` the page asked for is the one case that still answers: the turn stops, keeps what already arrived, and ends with `done` so the page can stop waiting. A socket the same page replaces — a reload, or the watchdog giving up on a socket that went silent — is not the page leaving, so the turn runs on and the frames produced while the swap happens are held for the socket that attaches next.

The page itself is plain scripts with no build step, so the load order in `web/index.html` *is* the dependency order. The modules and the static page resolution are in [web/ui.md](web/ui.md).

---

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

`Runtime` still owns the connected `mcp_clients_`, but the connect/disconnect sequencing itself lives in `pu::mcp` as three free functions (`ConnectMcpServer`, `ConnectMcpServers`, `DisconnectMcpServers`); `Runtime` holds the result rather than driving the loop. Because a client remembers the server it was built from (`McpClient::ServerName()`), registration pairs tools with their server without reaching back into the vector for the last element pushed.

`Toolbox` is a value member of `Runtime` and `RebuildToolbox` empties it in place rather than replacing it, so the registry keeps one address for the process lifetime. The executor still receives it by reference per `Execute` call, but the reason is ordinary parameter passing rather than self-defence: there is no second address to be left pointing at, and no uninitialized state to guard against.

`Toolbox::RegisterTool` returns `false` instead of throwing when a name is empty or the tool is null. Both conditions are knowable at the call site, so the caller decides — `RegisterBuiltinTools` names its tools statically and ignores the result, while the MCP loop warns and skips the one tool whose sanitized name was rejected.

An `McpTool` holds its client through a `shared_ptr`, so a rebuild dropping the runtime's reference does not pull the client out from under a tool that still refers to it. That is what makes the order of the first two steps above a matter of tidiness rather than correctness: whichever runs first, no tool outlives the connection it calls through.

---

