# Runtime, lifecycle, and cancellation

How one `Runtime` instance is built, stopped, and shared between the CLI and `pu serve`. The
call graph and the member lists are in the code; this page states the contracts a reader
cannot infer from it.

## One Runtime, assembled not constructed

`app::BuildRuntime()` (`src/app/runtime_assembler.cpp`) returns a `std::unique_ptr<Runtime>`
that owns its collaborators. `Runtime` is not a singleton, is neither copyable nor movable,
and `Initialize()` creates no collaborator of its own beyond a default `JsonSessionStore` when
none was injected. Every path that reaches a `Runtime` passes through `Initialize`, so the
members expose no "was it initialized" check. `CommandRouter` keeps an `ICommandContext&`
back to the `Runtime` the assembler built, which is why it must stay put after assembly.

`Initialize()` loads `agents.json` and restores `<workspace>/.pu/session.json`; `Shutdown()`
saves it. There is no manual save, load, list or export.

`pu serve` runs the same `Runtime` behind a Boost.Beast server
(`src/serve/serve_server.cpp`): one strand per connection, so an idle preconnect cannot stall
another page; request line and headers have a 30s deadline; one session owns one page, and
the `?client=` tab name lets the same tab reclaim it. Runs queue to a single `SessionRunner`
worker; its token is read by value so `cancel` reaches an in-flight turn. Schema and routes
are in [web/api.md](web/api.md).

A chat request budgets connecting, writing, waiting for headers and waiting for body bytes
separately; the body budget is idle time, not total turn time. A timed-out request gets one
fresh attempt, so one stalled turn cannot multiply the body deadline across the general retry
count ([providers.md](providers.md#retries-and-deadlines), [errors.md](errors.md)).

## Cancellation is a token, never a flag

A turn is steered by tokens, so two turns in one process cannot stop each other.

| Channel | Scope | Effect |
| :------ | :---- | :----- |
| `cancel` | the turn, a running command included | The turn ends, the reply keeps what already arrived, and every tool call it never ran is sealed as interrupted |
| shutdown | the process | Every turn in flight is abandoned, and its partial reply is not persisted |

A command is not stopped on its own: the composer's one button ends the turn it belongs to.
Sealing appends a `tool` node carrying `kCancelledReceipt` after the interrupted assistant
node, making it the leaf so the next request carries it; only `pending` counts as unfinished,
so sealed calls do not block `/rewind` or an agent switch.

`platform::ShutdownRequested()` is process exit, never cleared once set, and **not** a turn's
cancel token; `platform::ShutdownToken()` exposes it as a `CancellationToken`. A cancelled
turn keeps its partial reply and seals unrun calls because the session goes on; a shutdown
persists neither.

`approval_patterns` does not refuse a command, it parks the turn thread until a person
answers. The wait is bounded: `kApprovalTimeout` (ten minutes) releases the waiting turn with
a refusal receipt saying nobody answered, so a page nobody looks at cannot hold a turn
forever. An approval whose page goes away is abandoned on the spot.

## The HTTP handler contract

`DispatchHttpRequest` (`src/serve/serve_http_routes.cpp`) finds the route row, checks `Admit`,
parses the body once, takes `io_mutex`, wraps the handler's return in the row's envelope, and
maps a thrown `std::system_error` by code: `400` caller fault, `502` provider failure, `501`
unsupported route. An audience refusal is `403` before the handler runs.

A handler computes and returns against `Call` (runtime plus connection facts) rather than
reaching for the socket, so the audience rule lives in one place. Each route row declares
`Route::key` (the envelope member such as `messages`; empty means the handler's object is the
answer) and `Route::audience` with no default — adding a route requires deciding who may read
it. Page resolution and the served-file allowlist are in [web/ui.md](web/ui.md).

## What the session keeps

`Runtime` holds one `current_session_`. `schema_version` sits beside `conversation` and
`session_spec`; an unsupported version is discarded with a reason rather than read
best-effort. The system prompt is never stored: it comes from `agents.json` each start.

Sibling fields of `conversation`: `usage` (keyed by assistant node — token counts, reported
credit, provider-call count, duration, answering `binding`; visible to the page, never sent to
a model), `conversation_ids` (upstream continuation ids keyed by product, protocol, model and
address, expired after seven days and cleared by `/clear`), and `session_spec` (active agent
and any `/reasoning` override).

A `usage` row exists exactly for a node the chain still carries: `Session::RewindBefore` and
`Session::Clear` prune the ledger where they move the chain, so `/rewind` and `/clear` drop the
spent money together with the turns, and a conversation emptied by `/clear` leaves no file
behind for the next start to read. A turn that appended no assistant node records no row at
all rather than inheriting the row its predecessor left.

`conversation.history` holds `nodes` (id, UTC timestamp, parent, one role payload) and `leaf`.
Ids are independent of position, so `/rewind` moves `leaf` without deleting, and the next
append drops unreachable nodes. An attachment block names a pager buffer in `source` and
holds no bytes; the runtime hands the projection an id-to-bytes lookup so `pu_llm` never
learns what a buffer is. A tool call is `pending`, `completed`, or `interrupted` — storage,
the session file and `/api/history` all use those three words, while `running` is
transcript-only live state.

### Each node is rendered, not stored

`BuildRequestPath` reads the graph and writes the message list. Nothing it does is stored: a
rewind, a reload or a second reader sees the graph as it was.

| Tier | What survives | Enters when |
|---|---|---|
| live | the whole text | newest run for its source, or a page read deliberately after |
| receipt | verdict, `page`, `buffer`, `extent`, `superseded_by` | a newer run of the same source was read |
| tombstone | the verdict fields with no cursor | it is a superseded receipt and more than the newest six receipts are |

Applied per node, monotone: a decision may only move a message down, never back up. Neither
tier removes a message — a receipt keeps its place and loses only its text and the cursor
into it, which is what keeps every `tool_calls[].id` beside the `tool_call_id` that answers
it, since a `tool` message whose `tool_call_id` names no call is rejected by every provider.

The entry condition is a count, not a size: a byte count cannot be turned into tokens without
the model's tokenizer. Six is the length of a plan-and-verify cycle, so being wrong costs one
round of rereading. Nothing is trimmed here; the caller keeps context within the window by
delegating work.

Each stored node is rendered into one `ChatMessage` on the way out
(`src/session/request.cpp`). That makes `ChatMessage` a compatibility view rather than a place
to grow: a new context feature belongs to `MessageNode`.

## A model that refuses a sampling key

A sampling key belongs to the model, not to the model binding: a model may fix one of them and
refuse the rest. The catalogue says nothing about it, so the refusal is the only place the
fact is readable. When a provider answers `400` naming exactly one of the keys the request
carried, the turn is replayed without that key and the reader is told which key and why; the
key stays out for the rest of the turn. A refusal that names no key, or two, is a refusal.

## Tools

Tools return the JSON envelope in `src/tools/tool.hpp`. The executor stores it verbatim, reads
`output`/`error` only for callbacks, and returns the same envelope for an absent tool.

Rules live in each enabled tool's `Description()`, so disabled tools send no guidance and the
model learns sandbox constraints from refusal receipts rather than from a repeated preamble.
A tool runs as a child process in its own process group and answers with stdout and stderr
merged into one stream; a stop kills the group and is honored while the stream is being read,
so a quiet command is still interrupted. The reasons for the group, for not using `popen`, and
for the read being a poll tick are in `src/core/process.cpp`, beside the code.

`ToolContext` holds raw pointers into values that must outlive the tool call, so the `Control`
and `Approval` structs it points at are `Executor` members, not locals. `Control` is present
only when the caller supplied a stop token — the CLI has no channel to stop a command.

### Delegation

`ask_dir` is the one tool that runs a turn rather than a command, and the only place a
`Runtime` is built by another `Runtime`. `Runtime::Delegate()` constructs a second instance,
points its `workspace_root_` at the target directory, marks it `ephemeral_` and `delegated_`,
initializes it and calls `ProcessInput` — the same path the user's own turn takes, so the
child gets the same executor, tool loop and receipts. It is a second loop, not a special case
of one, so the whole of it lives in `src/runtime/runtime_delegate.cpp`.

**One hop, by construction.** `RegisterBuiltinTools()` registers `ask_dir` only when
`config::EnablesTool(agent, "ask_dir") && !delegated_`, so no visited-directory list is
needed. A workspace that has not said yes is never built: `Initialize` refuses a delegated
`Runtime` whose own file does not declare `delegation: "open"`. See
[limitations.md](limitations.md#delegation) for the consequences.

**Stop and deadline cross the boundary.** `Delegation` carries the asking turn's
`cancel_token` and a `timeout` (ten minutes; zero uses the platform default).
`Runtime::StopRequested()` folds the token, deadline and `platform::ShutdownRequested()` into
one question that `Executor` checks via `SetStopCheck()` at each round and before each tool
call. `ProcessInput` injects the current token into `AskDirTool` per turn because `Toolbox`
outlives a turn. `DelegationResult` carries answer, error, usage and a `stopped` flag
distinguishing a stop from a fault.

### MCP

Servers are configured per-agent via `mcp_servers`, each started as its own client with its
tools registered under the `mcp.<server>.` prefix. A non-empty `url` selects the HTTP
transport, otherwise a stdio child is spawned on both POSIX and Windows. A server reached over
HTTP keeps the session it names: the `Mcp-Session-Id` its initialize answer carries is echoed
on every request that follows, beside `MCP-Protocol-Version`, and the handshake declares
2025-06-18. The GET stream a server may open for its own notifications is not read.

**How MCP and `tools` meet.** The two libraries are siblings with no edge between them:
`pu_tools` states what a turn may call and `pu_mcp` states how a server is reached. The join
is `runtime::McpTool` (`src/tools/mcp_tool.hpp`), a `Tool` whose body is one `CallTool` —
written as a member of either library, that library would link the other for no reason but
this file. An approval pattern names a builtin by name, so an MCP tool is not gated by it.

Closing a pipe does not wake a blocked `read()`, so the stdio reader polls with a deadline and
a stop flag. `Stop()` sets the flag, closes the child's stdin, joins the reader, then signals
the child with a bounded wait before killing it.

## Streaming

Chat runs exclusively over the `/ws` WebSocket. A run message is queued to the
`SessionRunner`, whose single worker starts `ProcessInput`; its `OutputCallback` receives one
ordered event stream for text, reasoning and tools, mapped to WebSocket frames in the order
the provider emitted them. The frame schema is owned by [web/api.md](web/api.md).

The read loop is what an asynchronous stream buys: a connection parked in a synchronous read
cannot be woken by closing its socket, so a shutdown would wait on a client that will never
speak again. Here the run happens on the runner's own thread and the stream belongs to the
strand, so shutdown stops the `io_context` and every read returns at once.

A provider's SSE body is read header-first in bounded pieces by
`BeastHttpClient::StreamRequestAsync`, each handed to the line parser as it lands; error
bodies are collected whole so their message is readable.

## Responses API remote state

The handle is memory, not transcript. The local session is the conversation's source of
truth. A `responses` route may continue from the server's state: the handle one round earns
is the next round's prefix, so a turn sends `previous_response_id` and only the input that
follows the last assistant item. `instructions` is sent every turn — the system prompt is
agent configuration, not remote state.

- `Session` holds one `Continuation` — the `response_id` and the endpoint fingerprint it
  answers for. Never serialized; a restart replays.
- `Runtime` hands the slot to a turn only when the route's `server_state` capability is set,
  and clears it on endpoint switch, agent switch, and rewind.
- `Executor` offers the handle when the fingerprint names the endpoint in force, and stores
  each reply's `response_id` back. A failed round clears it.
- `ResponsesProvider` is the only code that reads or writes the field on the wire.

A product that refuses the handle costs one attempt: the provider replays the local history
whole, and the reply earned that way earns no handle. Whether a failure counts as a refusal
is the product's own rule, carried by `RouteAdapter::RefusesContinuation` — the generic
streaming layer asks the route rather than guessing from any `system_error`. A route that
does not support the field declares `server_state = false` and never sends the handle; a
refusal answers `501`.
