# Release notes

Notable changes, newest first. Reasoning for older changes is in the commit that made them; current behaviour is in the document that owns it (see [Where Things Live](CONTRIBUTING.md#where-things-live)).

## Unreleased

### Added

- The `bash` tool tells the agent that `.pu/memory/` may hold short-lived notes, so it can list that directory with the command it already has instead of relying on a separate memory protocol.
- An `ask_dir` result names who answered: the child agent's name and model ride the tool result, and the tool card shows them beside the output, so a delegated answer says whose work it is.
- The WorkBuddy upstream contract and the staged migration target are recorded in `docs/design/workbuddy-upstream.md`.
- `ask` and `chat` show live tool progress on stderr while stdout stays the answer.

### Fixed

- A failed Windows configuration replacement now names the operating system's reason instead of only the path.

### Changed

- **Breaking** The product row is named `product`, not `vendor`, throughout the contract: `ProductId` and `model::Product` in code, `"product"` in `agents.json` and the Web API, `--product` on the CLI and `/api/products` for the product menu. The old name is kept nowhere; the model families a product serves — `deepseek`, `glm`, `minimax` inside `workbuddy` — stay catalogue entries, because the table splits per product, not per model.
- **Breaking** The product ids are product names too: `tencent` is now `workbuddy` and `nvidia` is now `nim` — in the enum (`kWorkBuddy`), the descriptor directories and targets, the setup wizard and every listing that names the products. Keys still come from `TENCENT_API_KEY` and `NVIDIA_API_KEY`, named for who issues the credential rather than for the id.
- Third-party page assets move from `web/vendor/` to `web/lib/`, so the bundled-dependency directory no longer shares its name with the product row.
- **Breaking** `ollama-cloud` is gone as a product name. The local and hosted routes now belong to `ollama`: `ollama-native` reaches `http://localhost:11434`, while `chat-completions` reaches `https://ollama.com/v1` and requires `OLLAMA_API_KEY`; the default Ollama route remains `ollama-native`.
- Product descriptors now live in individual static libraries under `src/products/`, joined by an explicit registry; the product list and public lookup behavior remain the same.
- Upstream transport deadlines now name the request write, response header and response body separately. Request writes and response headers use a 30-second idle budget, while response bodies keep the 300-second idle budget; a timed-out request is tried once more rather than the full general retry count.
- OpenAI-compatible streams merge parallel tool calls by index, stop at `[DONE]`, and drop truncated tool calls when the sentinel is absent.
- Upstream business codes now distinguish retryable queue/load failures from capacity, quota and refusal codes.
- Upstream conversation ids persist per endpoint, protocol, model and address for routes that send them; they expire after seven days and clear with conversation history.
- Tencent request normalization now belongs to the Tencent route: it merges adjacent tool calls, moves non-tool messages behind their results, drops orphan tool traffic and applies the upstream token floor without naming the product in the common protocol layer.
- A stream with no parseable data frame is now a `bad_response` instead of a silent empty reply; usage aliases belong to the product route, while Anthropic and Responses fields stay in their own protocols and an unreported total is never inferred.
- The WorkBuddy default now points at `https://www.workbuddy.cn/v2`; `https://copilot.tencent.com/v2` remains usable as an explicit alternate base.
- Tencent catalogue entries read nested `reasoning` fields, `can_disable_thinking`, supported levels and image modalities, and serve them through `/api/catalogue` for the Web thinking menu.
- **Breaking** `system_prompt` is agent-level only; a prompt nested inside `model_binding` is refused. The agent file stays the one place for the persistent instruction, and short-lived workspace state belongs in `.pu/memory/`.
- **Breaking** The `persona` agent field is gone; a system prompt is configured as `system_prompt`, not as a second file form. Persistent instructions belong in the system prompt and short-lived workspace state belongs in `.pu/memory/`.
- **Breaking** The configured model target is now `model_binding`, not `endpoint`, throughout the external contract: `agents.json` uses `"model_binding"`, the chat command is `/model-binding`, the Web API is `/api/model-binding`, and the session answer uses `model_binding_model` / `model_binding_address`. The C++ value object is `model::ModelBinding`; no endpoint alias is kept.
- The executor no longer prepends a generated environment, security-policy or working-directory preamble. The system message is the agent's own prompt with its identity folded in; the host OS moves into `execute_bash`, and tool guidance and sandbox constraints travel with the tools that enforce them, so a model reads them only when that tool is enabled or refuses a call.
- **Breaking** A workspace is asked as a sub-agent only if it says yes. `agents.json` gains `delegation`, `open` or `closed`, and silence means `closed`: a workspace that has not said yes is refused rather than answered, in its own words. A workspace that wants to be callable says so in its own file.
- The Web status bar shows what the session has spent instead of the last reply's prompt, so an empty reply no longer reads as `0 tok` beside a populated total. The bar beside it still gauges this reply against the model's window, and the tooltip names the two figures separately with turns, calls, elapsed time and price.

## 0.7.5

### Changed

- **Breaking** The `tools` list is the whole truth about what the model is given. It names MCP tools now -- `mcp.<server>` takes a whole server, `mcp.<server>.<tool>` takes one -- and a tool not listed is not sent, where before a listed builtin still left every MCP tool on the wire. A workspace that kept a `tools` list beside an `mcp_servers` entry names the server's tools there.
- `pu check` estimates what the toolbox puts on the wire: a token count for the enabled builtin definitions beside the tools list, with the configured MCP servers named as not counted, so a small context window sees what the definitions take before a turn is sent.
- Added the multi-agent design note: explicit `agent_id`/`turn_id`, per-agent state, capability security, staged process isolation and an OIDC hook.
- `thinking: default` is refused everywhere it can be named: `agents.json`, `/api/endpoint`, `/api/settings` and `/thinking`. `auto` is the only word for no override, and an endpoint saved with it carries no `thinking` key.
- An unknown `agents.json` field is refused when the file is read, rather than reported by `pu check` as a warning; `pu check` now reports the values the build uses and nothing else.
- A session file this build cannot read is discarded instead of being copied to `session.json.bak`; the reason is logged and a fresh conversation starts.
- Realtime tool calls run through the workspace's own tools: the relay declares the workspace's tools to the realtime session, watches the stream for function calls, and routes each call through the page's own approval bar -- the `resolve_approval` frame is intercepted, for pu rather than the model -- then executes it under the endpoint's security policy and returns the output as a `function_call_output` so the model continues. The execution runs on its own thread, because the approval wait cannot hold the strand that would deliver the page's answer.
- An assistant turn's time and figures share one line under the reply: the usage frame carries the turn's timestamp from the record, so a live reply and a replayed one draw the same foot without a refresh.
- The page reads the rest of what the record already carries: a stored turn shows its timestamp under the bubble, the usage line counts reasoning tokens and unread product fields, and a failed turn names the error frame's status as upstream, refused or local before its words, so a reader can tell whose fault it was without parsing the message.
- The page renders the math a reply carries: a text block streams as raw text, and when the block completes `renderMarkdown` hands the `$...$` and `$$...$$` spans to the producted KaTeX, so a formula draws as itself instead of its dollar signs. KaTeX lives beside marked and purify under `web/product/`, for the same reason they do -- a page attached to a local server has no business fetching its renderer from a CDN.
- `pu serve` relays the omni model's realtime voice: a WebSocket upgrade on `/v1/realtime` is bridged frame-by-frame to the endpoint's own realtime server (the OpenAI Realtime event shape -- audio in as 16 kHz PCM, interleaved text and 24 kHz speech out), so a page holds a full-duplex voice conversation through the origin and admission it already has. The bundled page carries no voice surface of its own; the relay is there for a client that speaks. The stream is recorded as turns, both sides of it: when the user stops speaking, the accumulated buffer is transcribed through the endpoint's own dictation route -- the words are shown to the page and land as the user's turn before the model answers -- and the reply's words land in the session when the response completes.
- An endpoint can speak its replies through the OpenAI speech shape: `POST {address}/audio/speech` takes the reply's text and answers 24 kHz wav -- this build's `llamacpp` server answers it for the omni model. `speech_address` dials a different server than the one that chats; `speech_voice` names a voice when the server offers one. The serve route `/api/speech` forwards to it; a page surface for playing the answer is not part of this change.
- `Conversation::Append(role, text)` is gone: no production call site used it, and it restated the assistant-block shape the executor already states. The test helper shapes the message it needs.
- The interface tree is the cross-module contract and nothing wider. The four provider headers that only the llm module and its tests read -- `anthropic_provider`, `ollama_provider`, `responses_provider` and `openai_protocol` -- live beside their sources under `src/llm/`, and a test includes a module-internal header through the src tree.
- A wire failure crosses as the library raised it. The `pu::net` category is gone: the HTTP client throws the beast/asio code itself inside `std::system_error`, the retry set and the serve boundary read the conditions the code answers to, and the client's own detections -- an expired deadline, TLS certificate material, a request refused before sending -- are `core::errc` enumerators. A request body that is not JSON reaches the route as the parser raised it and answers 400 in the parser's own words.
- A message a turn appends carries the moment it entered the record: the executor appended user turns, assistant turns, tool receipts and a cancelled round's partial blocks without a timestamp, so the session file and `/api/history` carried an empty field. `Conversation::Append` stamps the moment of append when the message names none, and a message that names one keeps it.
- The tools the model invokes live in `tools/` under `pu::tools`. The compound `agent_tools` said nothing its directory did not already say, and with the human-invoked commands in `cli/` the one name `tools` means one thing again. The CLI's option helpers move to `pu::cli` with the namespace they were wearing.
- What the provider sends that no parser reads rides the turn's record: unknown keys by dotted path with their values (capped), and unknown block kinds, event kinds and finish reasons among them. The usage frame, `/api/history` and the session file carry it, so a product's new field is data for the page rather than a silence.
- A field whose shape changed is named in the log where it is read -- a string gone array degrades to absent, loudly. An explicit null reads as absent, quietly.
- `TokenUsage` carries `reasoning_tokens` where a product reports one, and the turn's usage record carries it beside the totals.
- A turn the product or its protocol cannot carry exits `1`, not `2`: `not_supported` is a refusal no retry mends, like the address refusals beside it.
- The thinking a turn streams reaches the terminal. With no frame path to forward to, reasoning goes to stderr under a `thinking:` line; stdout keeps the reply alone, so a pipe still reads what was asked for and nothing beside it.
- The `error` frame a failed turn receives carries `status`, the HTTP status the failure would answer with at a route, so a page can tell an upstream refusal from this build's own fault without parsing the words.
- A provider refusal carries its facts as fields. `pu::http::StatusError` is what the HTTP client throws for a status it will not pass on: the status, the URL, the peer's own body and the `Retry-After` it named travel on the error beside the code that says what it meant. The layer that told a 404 from anything else by parsing `HTTP error ` out of the message reads the field now, and a `Retry-After` replaces the exponential backoff -- the seconds form, capped at a day, past which the hint stops being a wait.
- A turn failure keeps the code it was caught with: `ExecutionResult` carries the `error_code`, and the exit status reads it. A request this build refused before it sent -- an address with no scheme, a scheme it does not read -- exits `1`, the invocation's fault, instead of the provider's `2`.
- An MCP server's error reply is `mcp::errc::server_refused` carrying the server's own message, not an unnamed `std::runtime_error` carrying raw JSON; the serve boundary answers it 502.
- A flag's cardinality is on the spec (`cli::Arity`), not sniffed from its name inside `cli::Declare`.
- A config file failure names what the OS said (`cannot write ...: Permission denied`), and the provider's full error body reaches the debug log at the door that threw it.
- Web sources are grouped by responsibility under `core/`, `blocks/`, `input/`, `shell/` and `stream/`. The scripts stay classic globals in the same load order, and the CMake asset dependency and project-rule test now track nested files.
- An assistant turn keeps the provider's ordered output: reasoning, text and tool calls are stored as peers in `output_blocks` and replayed in that order. The ordered blocks are the one assistant-output representation; request views, CLI text and the page are derived from them. A thinking signature lives on its reasoning block and a tool's status lives on its tool block, so neither needs a parallel store.
- Non-final assistant output stays as independent reasoning and tool blocks beside the final text. Each block is open while it streams and folds as soon as it ends, and replayed history applies the same fold; no presentation-only group stands in for them.
- Elapsed time is now execution metadata beside output: each turn records monotonic total duration in usage, the CLI prints it with `--show-usage`, tool cards show their own duration, and live usage frames carry per-round and per-tool splits.
- Usage records the product's own `total_tokens` where it reported one, and a finished turn carries its actual product and model so the page measures the prompt against the window that answered it.
- `/api/history` carries `output_blocks` as the one assistant output representation; the page reads each block's kind, text or tool, signature and status directly.
- The page uses the canonical block kinds with no fallback aliases or group renderer.
- An assistant `ChatMessage` reads its text only from `output_blocks`; `content` remains the body for user, system and tool messages.
- Reasoning uses reasoning `OutputBlock`s directly instead of a parallel `ReasoningBlock` view; request echoing and thinking-mode fallback read the stored block stream.
- Tool argument and result previews no longer create their own scroll area. Long tool output scrolls with the transcript instead of trapping the wheel in a nested preview.
- Assistant nodes no longer carry a derived on-disk `content` beside `output_blocks`, and `ChatResult` no longer caches text, reasoning or tool calls beside the ordered blocks. Both were write-only copies of blocks that were already stored.
- The session schema is `12` because the old parallel assistant fields are gone. A session written by an older build is kept as a `.bak` and a fresh conversation starts, rather than being half-read into the new shape.
- Provider diagnostics that only described what this build happened to inspect (`raw_usage` and `unread_fields`) are gone. Usage carries the counts the provider answered with, and an unknown field is not a turn failure.
- The dead mid-turn note channel is gone: a note written into an assistant turn split that turn on replay, so a refresh showed it after the reasoning, and the frame was never sent by the page. Approval notes stay on the command they qualify: a stopped command carries its note in its result, and a refusal keeps it in `error`.
- A collapsed thinking block shows only its label and status. The trailing-line summary followed the stream and was a second copy of text one click away; expanding the block shows the full reasoning.
- The three side binaries are gone: `pu sse`, `pu probe` and `pu models` are the only front-ends to their command bodies, and installing the project installs one executable. `pu sse` builds its own HTTP client, so a URL and headers need no `agents.json`; the two provider-reading commands still read the configured product.
- The pager is compiled into `pu_session` and the serve registry into `pu_serve`. Both had one consumer, so neither is a library any more; the live server list now lives beside the server it describes.
- A route no longer copies the protocol it names. The path it is reached at, the provider that answers it and the probe body it takes are read from the protocol, so a route cannot answer with another protocol's shape.
- CMake 3.30 is the floor. CMake 4 removed the `FindBoost` module, so `find_package(Boost)` needs the policy that 3.30 sets; on CMake 4 the old floor warned and, where Boost ships no config package, failed to configure at all.
- The build asks for C++23 per target and compiles as strict ISO C++23: no GNU extensions, and the language level travels with the target that needs it.
- The test targets carry the same warning flags as the rest of the build, and the whole build is warning-free: an aggregate that a case fills in part says what the rest of its members are, so a missing initializer is a warning rather than a silent default.
- `model/` and `llm/` are one library, `pu_llm`. The product rows name the provider factories and the factories need the endpoint, so the two directories were one layer wearing two targets, and the split made the linker carry a cycle.
- A thinking level is a word the model itself answers, and it is sent unchanged: no table turns one product's word into another's, because which words exist is the product's fact and not this build's. `/api/catalogue` carries each model's own list, the Web sheet offers exactly those, and a word a product does not know comes back as its own refusal.
- `default` is now `auto`, and a file that names `auto` writes no `thinking` key at all, because a level that is not asked for is an absence rather than a word.
- `none` is sent as a top-level `reasoning_effort`, and the nested DeepSeek marker is gone: DeepSeek accepted `extra_body.thinking.type = "disabled"` and reasoned anyway, so a turn that asked for no thinking reasoned as much as one that named nothing. Measured levels per product are in [design/reasoning-effort.md](docs/design/reasoning-effort.md).
- A `messages` endpoint takes a token budget, not a level: it names `thinking_budget` and nothing else, because that api has no word for how hard to think. The budget goes on the wire unchanged, so nothing here decides what a level is worth.
- A thinking word this build has never heard of is kept as written and written back to `agents.json`, so the product's own refusal is what answers it.
- A route now names the endpoint keys it reads, and a key it does not name is refused instead of carried and ignored. `thinking` belongs to the three routes that have one; `thinking_budget` belongs to `messages`; neither route can hold the other's key.
- A route a product's row does not list is assembled per product, so two products asking for the same protocol no longer share one assembled copy and one set of keys.
- The key is the product's own environment variable — `TENCENT_API_KEY` for `workbuddy`, `NVIDIA_API_KEY` for `nim` — and `agents.json` never holds one. A product that reads a key and has none is refused before the request leaves, naming the variable.
- Switching the endpoint takes the key of the product it names. A turn that reached a product with the key of another was answered `401`.
- The send button is the ink and the stop button is the accent: the control that interrupts a reply carries the warning hue, and the one that sends does not.
- A document's relative links are checked by the suite now: a link that does not resolve from the file that carries it, or one that escapes the repository, fails `test_project_rules`.

### Removed

- The `pu::ListingTarget` that shadowed `model::ListingTarget` is gone; nothing read it. `ModelLister` and the listers live in `pu::llm`, where everything else in their header already lived.
- The parser that recovered an HTTP status from the failure's message is gone; the status is a field on the error.
- The global CLI error map is gone. `ExecutionResult` now carries the exit status of a failed turn, and the frame that owns command setup chooses the status of an escaped failure, so no table reclassifies a module error at a downstream boundary.
- The `pu_error` library is gone. Each module's category now compiles into the library that raises it: `pu.common` into `pu_base` and `pu.config` into `pu_config`, rather than a shared target that owned errors from neither.
- `/api/history` no longer derives `content`, `reasoning`, `tool_calls` or `tool_call_status` for assistant turns. `output_blocks` is the one ordered representation, and the page reads it directly with no fallback to the parallel fields.
- Step-based thinking folding and its indented step rows are gone. A long run of thinking blocks shows each block as the provider emitted it; no render-time `N steps ›` row stands in for them.
- The Web-only activity wrapper and its `2 thinking · 1 tool` summary are gone. Thinking and tool blocks stay independent peers and fold on their own.
- The `default_error_condition()` override is gone from every error category. It repeated the standard-library default word for word — the code's own identity — so a category now carries only what it actually says: its name and its words.
- `include/pu/core/base.hpp` is gone. It held the exception hierarchy, the cancellation flag and the uuid generator under one name that said none of them; each has a header of its own now, and a file says what it needs.
- The page directory is found in three places, not eight. The build copies the page beside the executable and the install puts it under the prefix, so those two are where it is; the guesses that a workspace somewhere else could answer are gone.
- The second exit code is gone. `pu::cli::ExitCode` and `pu::tools::ExitCode` were the same five statuses under two names, and the one the tools carried had no sandbox; the statuses belong to the process boundary now: the CLI owns the five numbers locally, and no shared header carries them.
- The forwarding layer under the `pu` command is gone: `pu::cli::RunSse` and `pu::cli::FormatSseEvent` only called the ones in `pu::tools`, and the entry to copy for `pu models` was read in a file of its own rather than where it is used.
- `model::InstallProductTable()` is gone. It installed the same table the fallback already returned, so the global it wrote was never read by anything else; `model::Products()` answers from the one table there is.
- `api_key` is no longer a field of the endpoint. A file that names one is refused, and the refusal names the variable to set.
- The `pu::` CMake aliases are gone. None of them was named by a target in this build.

### Fixed

- An MCP server reached over HTTP keeps the session it names: the `Mcp-Session-Id` its initialize answer carries is echoed on every request that follows, beside `MCP-Protocol-Version`, so a server that scopes its session no longer refuses the second request. The handshake declares 2025-06-18, the version the streamable transport already speaks. The GET stream a server may open for its own notifications is not read; a tool call is one request and its response. The output unification dropped the executor's fallback that wrote text tokens to stdout when no live callback was wired, so `pu ask` and `pu chat` answered with an empty line while the turn itself succeeded; the fallback is back, and the frame path that forwards to a callback is untouched.
- A mid-turn resync no longer reopens every block. The reconnect snapshot carries each block's `collapsed` and the page honors it now instead of forcing every collapsible block open, and the rendered nodes are reused rather than rebuilt, so a fold the reader made survives the resync.
- A streamed reply is no longer replayed after output has reached the reader. A late failure now ends that turn with its original error instead of duplicating text, reasoning or a tool call; retries only happen before any output is visible.
- Finished tool blocks fold as soon as their result arrives, and expanded tool output stays within the message width rather than widening the page.
- `net::errc::invalid_request` has words now. The enumerator was named without a `message()` case, so the one refusal it covers — a plaintext request this client will not send — printed as "an unknown failure", and the switch warned.
- `pu-sse URL` reads the URL the way the page says it does. The command refused a positional URL and told the reader to pass one, and the flags it takes were written out twice: once for `pu sse` and once for the binary beside it, which is how the two came to disagree. The command owns its flags now, and both front-ends read them from there.
- A model that refuses a sampling key no longer ends the turn. NVIDIA's `moonshotai/kimi-k3.1-pro` fixes `top_p` at 0.95 and answers `400` for any other value; the turn is now replayed without the key the refusal named, and the reader is told which key and why. A refusal that names no key, or two, is still a refusal.
- The status bar's thinking reading is gone. The level is a word the model answers, and a reader who wants it opens the sheet; the tooltip no longer says where to change anything, because `/thinking` is a second way in and a hover is not the place to name one.
- The product tooltip drops the route capabilities line, which was the same sentence the protocol field already carries under its menu.

## 0.7.4

### Breaking

- `backend` is now `endpoint`, `gateway` is now `product`, and `host` is now `address` across `agents.json`, the CLI, the C++ API and the Web UI. REST routes are `/api/endpoint`, `/api/products` and `/api/catalogue`. The full contract is in [configuration.md](docs/configuration.md#endpoint-and-protocol-contract).
- `protocol` is required and concrete. A missing or empty protocol is refused; the wizard fills the product default instead of leaving absence as a runtime state.

### Added

- NVIDIA declares a `responses` route beside its chat route. A model the product does not route to responses answers 404 at the turn.
- A `responses` route can continue from the server's state with `previous_response_id`; the handle is runtime state and is dropped on restart, rewind, endpoint switch or refusal.
- An endpoint can name its own dictation server with `transcription_address`, `transcription_path`, `transcription_model` and `transcription_api_key`. The Web page writes the address and clears both address and path when the field is emptied.
- `read_file` opens a text or image file inside the sandbox. Text is paged and images are attached to the next request.
- Messages carry content block lists, so an image can sit beside a question. Attachments live in the pager; the session keeps only their ids.
- The Web UI shows attachments returned by `/api/history` and `/api/attachment`.
- The Web status bar tooltip carries the route, address, catalogue summary, capabilities, window and credits for the endpoint in force, and names where a session setting came from.

### Fixed

- The product form names the route it chose even when it is the product's first; naming none kept the route in force, which made a product's second route a one-way door.
- Switching products redraws the model menu immediately, including on catalogue cache hits and when the protocol field is hidden.
- `GET /api/endpoint` answers the route in force, so the page redraws the protocol menu that chose it.
- HTTPS requests verify the certificate against the requested hostname and send SNI for DNS hosts.
- Remote plaintext HTTP endpoints are refused at the transport; loopback HTTP remains available for local servers.
- `pu serve` refuses a non-loopback bind unless `PU_SERVE_ALLOW_EXPOSE=1` is set.
- Anthropic endpoints receive the system prompt and environment context the turn built.
- A cancelled turn stores every tool call it never ran as `interrupted` rather than leaving it `pending`, so it no longer blocks `/rewind` or an agent switch.

### Changed

- Any protocol can be named for any product. A route a product's row does not list is assembled from the protocol table and cached. A row now says what is unusual about a product, not what it is permitted.
- Billing and the headers only a product sends moved from the product row to its routes. Two routes of one product can bill differently, and Tencent's fingerprint split into `static_headers` and `per_turn_headers`.
- `ProductId::kCodeBuddy` and `kCodeBuddyMessages` are `kWorkBuddy` and `kWorkBuddyMessages`.
- An attachment is accepted by the product that will carry it. `POST /api/attachment` stores any type and `/api/capabilities` answers what the product carries.
- Removed `--agent` from `ask`, `models` and `probe`; one `agents.json` names one agent. `delegate --agent` is unchanged.
- The build accepts Boost 1.83 again, Linux CI uses the packaged Boost, and Boost.System is no longer a dependency.
- A protocol is one file. Each protocol exports a `ProtocolSpec` from `src/llm/protocols/`; adding or removing a protocol is one file and one row.
- HTTP client deadlines are injectable through `pu::http::HttpBudgets`.
- CTest runs four Catch2 shards by default with isolated temporary directories. Configure `-DPU_TEST_DISCOVER_CASES=ON` to register every case separately.
- Design notes moved out of implementation comments into the documents that own them.

### Documentation and project layout

- Shortened `README.md`; command details now live in `docs/commands.md`.
- Renamed ambiguous `sse`, `models`, `probe`, and `setup` files to name their roles.
- Renamed CMake libraries: `pu_base`, `pu_sse_impl`, and `pu_cli` replace `pu_core_util`, `pu_tool_cli`, and `pu_core`. No compatibility aliases are kept.
- Moved Web UI and API documents under `docs/web/`.
- The CLI defect archive and `docs/design/next.md` are gone. Their current facts live in `docs/`, and the history remains in git.

## 0.7.3

### Added

- `llamacpp` is a gateway for a local `llama.cpp` server at `http://localhost:8080/v1`. It speaks the OpenAI wire at the paths the table already dials and reads no key, so it is one row rather than a provider class; an entry that says `"gateway": "openai"` pointed at a local port still works and now reads as what it says.

### Changed

- The model receives the whole stored transcript, in order, at the length it was stored. The tool-pair retirement and the large-argument substitution are gone; a superseded tool page keeps a receipt or a tombstone.
- Retry backoff is exponential only. The `Retry-After` header was parsed, capped and reported by machinery no caller held, so the promise it made in `providers.md` is gone with it.
- `pu sse`'s formatter moved out of the bottom library into `pu_tool_cli`, one layer above. `pu_llm` and `pu_paging` no longer link the way `pu sse` prints.
- The two `tools` directories now say who calls them: the tools the model calls live in `agent_tools/`, the commands `pu` ships live in `tools/`. The same headers, the same namespaces and the same three executables are built.
- `docs/ARCHITECTURE.md` is gone. The dependency stack went to `docs/layout.md`, the runtime facts to `docs/runtime.md`, the exit statuses to `docs/errors.md` and the known limits to `docs/limitations.md`; the CLI defect archive is kept for the commands that found each defect, and the defects still open are stated in `docs/design/next.md`.

## 0.7.2

### Added

- **A workspace with no `agents.json` is configured by being asked.** `pu setup` asks for the gateway, offering them as a numbered list with the first one already filled in, then the URL — blank meaning the gateway's own — then the key, asked only when that gateway reads one, and then fetches the catalogue and prints it with numbers so the model is a keystroke rather than a spelling. It writes `./.pu/agents.json` and refuses to replace a file that is already there. A listing that fails is not fatal: the model can be typed, which is what a machine with no route to the gateway needs. `pu ask`, `pu chat` and `pu serve` run the same wizard themselves when they find no configuration and have a terminal attached, so the command that needed a file runs against the file just written. A run with no terminal is asked nothing and keeps the familiar "Configuration file not found", because a wizard cannot read a keyboard that is not there.

- **Anthropic is a gateway of its own, not an OpenAI row with a different host.** `anthropic` speaks the Messages protocol format, which differs from the OpenAI one in four ways that are not renamings: content is a list of blocks rather than a string beside a `tool_calls` array, the reply is dispatched on the SSE `event:` name that OpenAI never sets, the system prompt is a top-level field rather than a message, and `max_tokens` is required rather than optional. `AnthropicProvider` builds the block list from the message the session stores and folds the block events back into the string and call list it stores, which makes it the one file where the two representations meet. Key in `ANTHROPIC_API_KEY`, read from `x-api-key` rather than a bearer, with `anthropic-version: 2023-06-01` on every route. A `tool` message becomes a `tool_result` block on a user turn because this API has no role for one; a text block is refused beside thinking, so `temperature` is dropped when a level is set. The catalogue answers the OpenAI `{"data":[{"id":...}]}` shape, so the same reader lists it.

- **A transient failure is retried, and a permanent one is not.** `core::WithRetry` and `RetryPolicy` now sit between `StreamingProvider::Chat` and one attempt, so every gateway gets the same behaviour from one place. A 408, 429 or 5xx doubles from 500 ms to an 8 s ceiling; a `Retry-After` header outranks that guess up to 30 s, and a value that is not a whole number of seconds is ignored rather than guessed at. `HttpError` carries the status it was refused with and says whether it is transient, so the decision is made from the failure rather than from a string. **Known defect:** a retry after output has started replays that output into a caller whose `on_content` already fired; only a failure before the first byte is safe to repeat, and this build does not yet distinguish the two.

- **Sampling knobs and structured output reach the protocol.** `top_p`, `seed` and `stop` are backend fields that are sent only when set, so an absent one leaves the provider's own default in place rather than substituting this build's. `response_schema` is sent as OpenAI's `response_format` with `strict: true`; Ollama has no such field and drops it. Each product spells them its own way — `stop` for OpenAI, `stop_sequences` for Anthropic, `options.stop` for Ollama.

- **Whether a gateway prefixes its catalogue ids with its own name is a row in the table, not a string comparison.** `Gateway::prefixes_agent_name` replaces the `gateway == "codebuddy"` test in `AgentNameFor`, so the next product whose ids are unique only inside its own catalogue declares it where it declares its host.

- **The model is told what it is spending, and who it is.** Three facts that were only in the source or only in the documentation now reach the model on every turn, because a model that cannot see them makes avoidable mistakes rather than avoiding them.
  - e tool-call budget for the turn is stated up front. It was enforced before and only reported once it ran out, which is the one moment a model cannot do anything about it.
  - e five exit codes `pu` uses — success, bad invocation, provider refusal, sandbox refusal, and stopped by a person — are listed with the distinction from a shell's own `exit_code` made explicit, so a command that exited non-zero and a run that was refused are not read as the same outcome.
  - agent's name and description are part of the system context, so a switch to another agent mid-session stops answering as the previous one.

- **A page looks like a page in the transcript a person reads.** A page of a 3500-line log was drawn exactly like a whole answer, because the envelope was dropped when the turn ended. `block-tool.js` now says `lines A–B of N` and, when something was dropped, which end was kept; a replayed turn carries `page` through `history.js`, so it draws the same as a live one. The field names were traced from the writer to the reader and the protocol form is covered by a test against the real serve stack, but the front end itself is not executed by any test — this repository has no JavaScript runtime in its toolchain.

The transcript is now bounded on four axes rather than three. All four are described together in [runtime.md](docs/runtime.md#paging-and-the-request-view).

### Changed

- **Two gateways are named after their products.** The hosted NVIDIA row and the CodeBuddy row took company-facing spellings, and their keys are read from `NVIDIA_API_KEY` and `TENCENT_API_KEY`. The new names are what the gateway table, the setup wizard and a `backend:` line read; the old spellings are not kept as aliases, so an `agents.json` naming one has to be updated by hand.

- **One agent can be the whole file.** An `agents.json` with `name` and `backend` at the top and no `agents` array and no `default_agent` is read as a one-entry table whose default is that name. A file that describes one agent has nothing to choose between and nothing to default to, and the two keys that exist to answer those questions are the two its reader has to skip past. The table form is unchanged; a file with neither an `agents` array nor a `backend` is still a table missing its array.

- **Three names that described the wrong thing are gone.** None of them changes what the program does; each one named a file or a module after something it was not.
  - rc/exec/run.cpp` became `src/core/process.cpp` in namespace `pu::core`. It runs one child process and reads its output; nothing about it is an executor, and the collision with `src/runtime/executor.cpp` — the tool-call loop, which is — made both names unreadable.
  - rc/app/serve*` became `src/serve/` in namespace `pu::serve::detail`. Six of the ten files in `src/app/` were the HTTP server, and they declared `pu::cli`, so neither the directory nor the namespace said what they were.
  - lm/probe.*` became `llm/field_capture.*`, and `ProbeReport` / `ProbeStream` / `FormatProbeReport` became `FieldCapture` / `CaptureFields` / `FormatFieldCapture`. It collects the field names a gateway actually sent; it does not probe a gateway, which is what `pu probe` does and what the name made people look for.

- **Four interfaces that reported one fact through two channels now report it through one.** None of these changes what the program does. Each replaced a parameter whose only job was to be written into, or a literal whose meaning was its position, with a value that says what it is — so a caller cannot pass the wrong thing without the compiler saying so.
  - untime::Turn` is a public aggregate instead of seven numbered arguments, and a provider call's fate is `ProviderOutcome` (`kReplied` / `kFailed` / `kStopped` / `kAbandoned`) rather than a cross-round `bool abandoned` the loop had to keep alive between rounds.
  - xitCode` is an `enum class` in both `app/cli.hpp` and `tools/exit_code.hpp`, which exposed two functions that had been declared `int` while returning an exit status: `RunProbe` and `RunSse` return `ExitCode` now, and only the two `main`s convert.
  - ext::Join` / `text::JoinQuoted` in `core/text.hpp` are the one way this codebase joins a list. Nine hand-written separator loops became calls to it; the empty-range result is a property of the helper rather than of each caller's accumulator.
  - xecutionResult::was_command` replaces `ProcessInput`'s `bool& is_command`. It sits beside `has_error` and `was_streamed`, which the same callers already read from the result; `ExitCodeForAsk` lost its second parameter with it.
- **`CommandRouter::Route` answers with a value, and an unknown command is now a failure.** It returned `bool` and wrote the text through a `std::string&`, so it could say "not a command" and "a command that failed" but not which. `CommandReply` carries `text`, `routed` and `ok` separately, and handlers return it instead of writing into a parameter they were given. The third fact exposes a real difference in chat: `/unknown` used to come back as handled-and-empty, which the front end guessed was an unknown command by testing whether the error text was empty. It is now routed-and-failed with `Unknown command: /unknown` as its own text, and the guess is gone. `pu ask "/unknown"` now exits 1: the router did answer, so the provider never ran and `kProvider` would name a failure that did not happen, but the line the caller typed was wrong, and `kUsage` is the status that says so. A command the router answered successfully still exits 0.

### Fixed

- **Six gateway accessors were defined twice, and only MSVC said so.** `GatewayName`, `GatewayNames`, `ParseGatewayId`, `DefaultHostFor`, `GatewayEndpointPath` and `ApiKeyEnvFor` each had an identical definition in both `src/model/backend.cpp` and `src/model/gateway.cpp`. GNU ld keeps the first one it finds and links; MSVC reports `LNK2005` and links nothing, so the Windows build of `pu_tests` had never linked on this branch. The definitions now live only in `gateway.cpp`, which is the file that exists for them.

- **A weak symbol the tools can do without is no longer emitted where it cannot be weak.** `RunDelegatedTurn` has a fallback in `src/agent_tools/delegation.cpp` so a build that links the tools without the runtime can still refuse a delegated turn, and a real definition in `src/runtime/runtime.cpp` that replaces it. That replacement relied on `__attribute__((weak))`, which MSVC does not have: on Windows the two were two strong definitions, another `LNK2005`. The fallback is now compiled only where the attribute exists. A Windows build that links the tools without the runtime no longer links at all, which is the honest outcome — the fallback exists to be replaced, and that is not something MSVC can express.

- **A replayed tool block carries `page` only when there is a page.** `web/history.js` wrote `block.page = msg.page ?? null` for every tool result, so a replayed turn put a `page: null` on calls that never paged — a different shape from the live turn, which omits the field, and from what the server sends (`serve_http_routes.cpp` writes it under `!parsed.page.is_null()`). The key is now written only when a page is present.

- **The rule against terminal escapes no longer walks a Boost tarball.** The case scans the source tree for control characters, and it skipped a hard-coded list of directory names — `build`, `.git`, `.pu`, `node_modules`. The Linux job unpacks Boost 1.86 at the top of the checkout, so `boost_1_86_0/libs/regex/test/regress/test_perl_ex.cpp` — a file in a regex test suite, which carries an escape sequence on purpose — was read as an offence and the case failed on CI while passing here. The scan now walks a closed list of the directories that belong to the project, plus files at the top of the tree, so a product drop beside the repository is not its business.

- **`pu probe --model X` and `pu models --model X` use the model X.** The rule that picks a backend for the two read-only commands returned the session's own backend as soon as no gateway was named, before it looked at `--model`. Both flags are accepted independently, so the model the agent was configured with was read instead and nothing said the flag had been ignored. The override now applies after the gateway choice rather than inside one branch of it, so neither flag can outrank the other silently.
- **The exit-status cases no longer read whatever `.pu/` the test process happened to sit in.** `Runtime::Initialize` resolves `.pu/agents.json` against the current directory before it asks `FindConfigPath`, so a runtime built outside its harness's workspace picked up the repository root's config — which names a different set of agents than the harness promises. The working directory is the isolation the runtime actually honours; `HOME` alone is not enough.

## 0.7.0

### Changed

- **`ask_dir` names who answers in one field, `ask`.** It used to take `agent` and `dir` separately, and every caller had to know which of the two a question wanted — a pair that could also contradict each other, since a named agent was only checked against `delegates` after the directory had already been resolved. One field removes the choice: a name the agent may reach is an agent, and anything else is a directory. The narrower reading wins on a name that is both, so a table that lists an agent and a directory under the same word still asks the agent, which is what it wrote down. A stored call that used the old pair is still drawn as it was.

- **`pu ask` no longer remembers anything.** It used to read `.pu/session.json` before the turn and write it after, which made the same prompt mean two different things depending on what had been typed earlier in that directory — and made the command unusable as a way to ask a question whose whole context the caller supplies. A conversation that is kept is what `chat` and `serve` are for. `ask` now sends the prompt and nothing else, and leaves the file alone.

- **`ask_dir` is drawn as a subtask block rather than a tool call.** It arrives over the protocol as a tool call and still is one, but what it holds is a whole conversation elsewhere: drawn as a step, the name or directory asked sat inside a collapsed block's argument JSON, and the answer was easy to read as work this turn did. The block names the agent or directory and the question in its header, repeats them with the answer in its body, and folds like any other step. No protocol change accompanies it — the same `tool_call` record is read differently.

### Added

- **`-C DIR` runs any command as if started in that directory.** A `.pu/` directory is a whole world: its own agents table, its own session, its own sandbox root. Nothing tied those three to one place before — `--config` moved the table alone, which is how a run could read one tree's configuration and write another tree's history. `-C` moves the root, and the rest follows from it, so a project with several directories configures a model per directory without the directories learning about each other.

- **`ask_dir` lets an agent ask another directory, and get back only its answer.** The turn runs there in full — reading files, running commands, paging output — and none of that reaches the asking conversation, which grows by one answer rather than by everything it took to reach one. It is worth doing only when that directory can find things out for itself, which is why it runs a whole runtime rather than sending a prompt to a model. The other directory's session is neither read nor written, and a relative path may not climb out of the asking directory.

- **An agent can be a directory, and one agent can hand a turn to another.** A `.pu/agents/<name>/` holds that agent's own table and, optionally, a `persona.md` whose text becomes its system prompt — a document rather than a string, because a character worth describing takes more than a line. `ask_dir` takes one `ask` field naming who answers, so the same question can be put to a cheap reader and to a careful reviewer without a directory for each; `delegates` names the agents an agent may reach and is the whole of what it may reach. `tools` narrows which builtins an agent has, and absent means every one, so a reviewer meant to be read-only has to say so. A delegated turn gets no `ask_dir` of its own, so a chain stops at one hop, and its cost comes back to the turn that asked.

- **`pu-sse` is a standalone tool, installed beside `pu`.** Reading a `text/event-stream` needed an endpoint and nothing else, but the only way to reach the reader was through the `pu` binary, which links a session, a pager and a tool box none of that work uses. The reader now lives in a library of its own and both entry points call it, so a script that only watches a feed runs without a workspace or a configuration file, and `pu sse` and `pu-sse` cannot disagree about what an event looks like. `cmake --install` places both, so one package still installs everything.

- **`pu-probe` is a standalone tool, installed beside `pu`.** A probe asks what a gateway sends, which is a question about a protocol format and not about a conversation: the subcommand could only be reached through a binary that links a session, a transcript and a pager. The capture now lives beside the reader in the layer with no session of its own, and both `pu probe` and `pu-probe` call it, so the field names one reports are the field names the other reports. The tool reads `agents.json` to find a gateway, because a host and a key are the one thing a probe cannot invent; it opens no session and keeps nothing between runs.

- **`execute_bash` answers with one page of a command's output instead of all of it.** The output is kept in a store that belongs to the session, `at` says where to read (`head`, `tail`, or a cursor taken from `page.earlier`/`page.later`), and a receipt carries `page`, `buffer` and `extent`: where the page sits in the command's whole output, which run produced it, and how much of that run survived the byte budget. A cursor names its own run and the store that wrote it, so one left by an earlier process reads nothing rather than a namesake; a page of a command that has since been run again is sent as a receipt naming the newer run, which is what keeps paging one log ten times down to one page. `paging` in `agents.json` sets the budget — see [docs/paging.md](docs/paging.md).

### Removed

- **Breaking** — **Peer messaging and the task board are gone.** Two `pu serve` instances could declare each other in `.pu/peers.json`, exchange a shared token, and hand work across as a job on the receiver's board: `send_to_peer`, `peers.json`, `PU_PEER_TOKEN`, the `/api/jobs` verbs, `/api/peer/message`, `/api/board`, and the board panel in the page. The one thing it offered that nothing else does is delegating across two machines, and the part worth having — "let another directory answer, bring back only the answer" — is what `ask_dir` now does inside one process: it runs the turn where the files are and returns the conclusion alone, with no second server, no token, and no state to reconcile. A workspace that carries a `peers.json` can delete it; nothing reads the file and no tool answers to it. A session whose turns arrived from a peer keeps its messages as ordinary user turns, so no file has to be rewritten — but `/api/history` no longer reports `from_peer`, and a cancelled turn is now rewound like any other.

### Fixed

- **An MCP server on Windows no longer leaks a little on every start.** The transport hands its reader thread a small record of the handle to poll and the flag to clear, and freed that record only when the thread failed to start — so a server that ran leaked one on each start. The transport now owns the record and frees it when it stops the reader.

### Changed

- **`pu sse --help` and `pu probe --help` say how the two differ.** Both reach a provider and both can show what it sent, so a reader working out which to run had to find the difference in the documents. The page now says it: `probe` reads `agents.json` for a gateway that is already configured, and `sse` takes a URL and headers and reads no configuration at all. Nothing about either command changed.

- **Breaking** — **The session API reports `gateway` where it reported `backend_type`.** The rest of the API, `agents.json` and the code all call the scheme a gateway, and the one field that used the older word was the field a page reads first. A client that read `backend_type` reads `gateway`; `backend_model` and `backend_host` are unchanged.

- **Breaking** — **`/backend <type> <model> [host]` no longer takes an API key.** A key typed at the chat prompt is written into the scrollback and into whatever records that terminal, so the command now refuses a fourth argument instead of accepting one. An endpoint that needs a key is named in `agents.json`, which is where every keyed endpoint was already configured and where the key can come from the environment. `/backend <agent>` and `/backend <type> <model> [host]` are unchanged.

- **`pu probe` is a developer tool and no longer appears in `pu --help`.** It captures a provider's raw stream for someone writing a `ResponseShape`, which is a question about a gateway rather than about an `agents.json`. It is unchanged and still documented in [README.md](README.md#core-commands); only the top-level listing and its `--command` hint leave it out. `pu models` remains the answer to what a gateway offers.

- **Breaking** — **`pu check --caps` and `pu check --entry` are `pu models --detail caps` and `pu models --entry`.** Both read the listing `pu models` already prints, and `pu check` now answers only its own question: what an `agents.json` resolves to, without contacting a provider. `pu models` also takes `--gateway` and `--model`, which it was the only listing command without. No configuration change.

- **Breaking** — **`session.json` is schema 9: a tool receipt carries `origin`.** The question it answered, the run that answered it and that run's rank are now written with the receipt instead of being parsed out of its text on every turn. A file written by an older build names schema 8, so it is moved to `session.json.bak` and a fresh conversation starts, with the reason printed. Nothing else about a session changed: a rewind, a reload and a page read after a newer run all behave as they did.

### Removed

- **Breaking** — **`GET /api/workspaces` and `POST /api/clear` are gone.** Neither had a caller: the page names another server from `/api/servers`, which lists what this machine is actually serving rather than every sibling directory that carries a `.pu/agents.json`, and it clears a conversation by sending the new one. A second way to say either thing was a surface to keep in step with no reader to keep it honest. `pu /clear` still clears a conversation in the terminal, and `/api/rewind` still steps back a turn over HTTP.

### Fixed

- **`pu check` no longer calls `paging` a field this build ignores.** The check keeps its own list of the keys a file may hold, and `paging` was missing from it although the parser reads it, so the command advised deleting a budget that was in force. The block's own keys are now checked too: `page_line` for `page_lines` is named instead of being silently ignored.
- **A test run no longer leaves roughly a hundred directories behind in the temp directory.** Both server fixtures point `PU_HOME` at a directory of their own, and both kept that path only for as long as the call that made it: the serve fixture held it inside the environment block that restored it, and the peer fixture held it in a local. Neither destructor could name the directory, so neither removed it, and every case left one behind. The path is now a member and the slot each destructor already used removes it. The two logging cases that named a fixed directory now use one of their own, so cases running in parallel no longer write to the same one. `ctest` names the temp directory too, so a fixture that is ever missed again leaves its files in the build tree rather than outside it.

## 0.6.0

### Breaking

- **`--host` is `--bind`, and `PU_SERVE_HOST` is `PU_SERVE_BIND`.** `host` already names a backend's upstream address in this program, and `0.0.0.0` is a legal bind and never a destination; the two are not the same question. A script or unit file that passes `--host` stops with an unrecognised option rather than binding somewhere unexpected, and one that sets `PU_SERVE_HOST` falls back to `127.0.0.1`. `serve` in `agents.json` takes `bind` for the same reason.
- **`GET /api/history` answers an object, not an array.** Every route now answers one envelope with the payload under the key its row names, so the listing is `{"messages": [...], "success": true}`. A client that read the body as an array has to read `.messages`.
- **`GET /api/servers` describes other servers, not this one.** An entry is `{"name", "port"}`: a label rather than a filesystem path, and no `current` mark, because the server that answered is the page's own and is no longer in its own list. A client that read `directory`, `host` or `current` has to take the name from `/api/session` instead.

### Added

- **The context bar has a figure to draw against.** `backend.context_window` in `agents.json` names how much context the model holds, and `GET /api/session` answers it so the page can fill its bar instead of leaving the count alone. Advisory throughout: nothing trims a prompt against it and no turn is refused for outgrowing it, so a wrong figure costs a misleading bar rather than a broken turn. It is stated in the file rather than read from the gateway because it is asked for while the session's lock is held, and a catalogue read there would stand between the page and every other request for as long as the gateway took — `pu check --caps` prints what each gateway reports, which is where a number to write comes from. `0` means nobody named one and the bar stays empty: DeepSeek reports 1M, CodeBuddy claims 1M and answers past 250K as though it fit, and NIM reports nothing at all.

### Fixed

- **A page opened over the network no longer loses its own name.** The header learned which workspace it was showing from `GET /api/servers`, and that route answers on the machine the server runs on: a page reached through `--bind` got `403`, and `refreshServers` returned on the failure without drawing, so `#server-current` stayed at its placeholder for the whole visit. The page's own name now comes from `/api/session`, which every caller may read, and the list is a separate fact that can be empty. A refused list still draws the header, with a tooltip saying why the switcher is unavailable.
- **A server whose process exited no longer lingers in the list when its pid is reused.** The registry decided liveness from the pid alone, and a pid is unique only among the processes running now: once its owner exits the number is handed to the next program, so the record read as alive and the page offered a switch to a server nobody could reach. Each record now carries the process's start time and is kept only while both match.
- **A reply no longer stops short of its last words.** A redraw waits for the next animation frame so a fast stream costs one paint rather than one per chunk, and ending the turn threw the bubble away before that frame ran: the queued text was dropped and the answer stayed on screen as a prefix of what the store held, which is why reloading showed the rest. Ending a turn now draws what is owed first. A tab in the background has the same hole from the other side: a hidden tab is not painted, so a redraw it is holding waits for the reader to come back, and the reply stops where they left it until then. The page now draws its pending frame as it goes out of sight.

### Changed

- **Who may read a route is a column of the route table.** `Audience` names `anyone`, `loopback` or `peer`, `Route` has no default for it, and the dispatcher holds no path names of its own — so a new route answers the question by compiling, and one whose answer changed fails a case that reads the table. `/api/workspaces` is now `loopback`: it answers this machine's directories and was previously readable by any caller that reached the port. `handle` signatures take a `Call` that carries the runtime, the board, the runner, and the three facts only the connection knows (the caller's address, the peer its token speaks for, and the port this server answers on).
- **One envelope for every answer.** `Route::key` names the member a payload is filed under, and the `Envelope` enum is gone, so a listing cannot invent a fifth shape. The shape `/api/history` answers is in **Breaking** above, since a client has to change for it.
- **The three audience refusals are three statuses.** `403` is a route that does not answer this address, `401` (with `WWW-Authenticate: Bearer`) is a peer route with no token or the wrong one, and `404` is a peer route on a server with no topology. A refused peer token was `400`.
- **The start-up banner names the port, not a URL built from the bind address.** `http://0.0.0.0:9000` was printed for a server bound to every interface, and that address reaches the reader's own loopback rather than the server. The port is the one fact the server knows; the address is whoever opened it.
- **`GET /api/servers` lists the other servers and leaves this one out.** The server that answered is the page's own, so a switch to it would be a control that does nothing. Filtering is by process rather than by directory, so two servers on one workspace do not offer each other. A sibling's address is that port on the host the page already reached, since a registry `bind` is not a destination. The entry's shape is in **Breaking** above.

### Added

- **The page names the servers on the machine, not the ports.** Each `pu serve` writes itself into `$HOME/.pu/serve.json` while it runs — the directory it serves, the address it answers on, and its pid — and removes the line when it stops, so a server started on port `0` is still listable and a crash costs a stale line that the next reader drops. The read and the write take a lock file beside it, so two servers starting at once cannot erase each other. `GET /api/servers` answers that list with `current` marking the server that answered; it is loopback-only, because its entries are filesystem paths. The header shows the workspace this page is talking to, with the others behind it once there is more than one, so remembering which port belongs to which directory is no longer the reader's job. Choosing one moves the page to it and rebuilds: the socket reconnects, the transcript and the board are read again, and the server left behind keeps running its turn, which is why the switcher is held while a reply is in flight.
- **The board has a panel on the page.** The sidebar gains a board that lists every open job with the peer it came from, its intent, its state, and — when the deadline has passed — that it is late. A blocked job is answered from there, since a question the page shows and cannot answer is a question a reader has to go to another terminal for. The panel reads `/api/board` on its own clock, because a peer moving a job is not something the session's socket reports, and draws nothing at all when the board is empty. That read is a route of its own: `/api/jobs` records the reader as heard from and takes its name from the token, and a page has neither, so the page route answers the work still owed and the few jobs that settled most recently, without the peers, and is refused to anything not on loopback.
- **A person can ask what is happening, and take a job back.** `POST /api/jobs/chase` records a note the holder reads in its digest and counts the ask on the job, leaving the job exactly where it is: a job that is slow is not a job that moved. `POST /api/jobs/drop` closes a job the person no longer wants as `cancelled`, which is a state only a person can bring about — a peer that could say it would be able to end a job it was handed without doing it. Both are drawn on the board panel next to the answer box, and both read by the holder from the board rather than from a message, so a cancellation that arrives after the work finished changes nothing.
- **A person can answer a blocked job.** `POST /api/jobs/answer` takes the job and the answer, records the answer as the job's `note`, clears the `question`, and returns the job to `working` for the peer holding it. It is a verb of its own rather than a `PATCH`, because a person has no name to present as `from` and borrowing a peer's would make the audit trail say a peer answered its own question. `blocked` was a state with no way out; this is the way out.
- **The board is in the model's context, refreshed every round.** `Runtime::SetContextDigest` hands the executor a function rather than a string, and `BuildStaticSystemContext` calls it on every round of every turn, so a job claimed mid-turn reads as claimed on the next round without the model asking. `Board::Digest(self_name)` lists the jobs this server holds — with the peer they came from, the intent, the state, any question it is being asked, and whether the deadline has passed — plus the jobs it handed out that have since closed, with their results. So a peer learns it was handed work, and learns its own outcome, without a message and without a poll. An empty board adds nothing to the request.
- **A hand-off is a job before it is a message.** `send_to_peer` posts the job on the receiving server's board, then sends the message that names it; the receiver claims the job before it queues the turn, and closes it with `done` and the answer — or `failed` and the error — when the turn ends. A board that refuses the job means nothing is sent at all, so a hand-off that the receiver could not accept never arrives as a turn. The tool takes an `intent` naming the work and an optional `due` duration, and answers with the job, the turn and the model.
- **A task board, so work handed to a peer outlives the message that asked for it.** A job is a shared object with an owner and a state — `open`, `claimed`, `working`, `blocked`, `done`, `failed` — and only the peer it is offered to may move it, so two peers can neither work the same job nor lose track of who holds it. `blocked` requires a question, because a job that stops without saying what it waits for is indistinguishable from one that was dropped. Declining is not a state: it records `declined_by`, counts up `declines`, and puts the job back to `open` for whoever is scheduling to offer elsewhere.
- **A peer is heard from by reading, and the reader decides what that means.** There is no heartbeat call: every board request carries `Authorization: Bearer`, so the peer a token belongs to is recorded as heard from at the moment of the read, and the same answer carries what the board holds. `online` is derived from the age of `last_seen` rather than claimed, so a wedged peer cannot report itself well and a peer with a wrong clock cannot look healthy. The pull is made by the turn loop rather than by a timer, so "still reading" and "still working" are the same statement.
- **Two clocks on the board, both derived, neither stored.** `due` is given as a relative duration when a job is offered and resolved to `due_at`, because a model can say how long it expects to need but not reliably what time it is; `overdue` and `idle_seconds` are computed on every read, so a job goes overdue by the passage of time alone. Overrunning and blocking are visible on the board rather than sent as messages — the only replies they invite are reassign or intervene, and both are the human's to make.
- **What a conversation has spent, summed and drawn.** `/api/session` carries `usage_total` (turns, rounds, prompt/completion/cached tokens, `priced_turns`, and a price only when every priced turn agreed on its unit). The page draws it under the context bar, and each reply carries a line with its own cost — including the cached share, which the file recorded but nothing displayed.
- **One settings table instead of a field per setting.** `thinking`, `temperature`, `max_tokens` and `tool_budget` are rows in `pu/session/settings.hpp`; `SessionSpec` keeps the session's overrides as a map, and `/api/settings` reports every row with the value in force and whether it came from this session or the agent. `/api/thinking` is gone: the page draws one row per setting the server offers, so a new row appears without a page change.
- A page is handed the frames of the turn that ran while it was not open, rather than needing a reload to see it: `SessionRunner` keeps a record per turn (the last eight) and gives the turn in flight together with the last finished one to whoever attaches.
- A user turn carries `from_peer` when it arrived from another server. The page names the peer where it would otherwise say "You", the field is in `/api/history`, and the model never reads it.
- `/api/rewind` refuses a turn a peer asked, since it is not this page's to take back.
- What each turn cost is now stored with the session and served by `/api/history`: prompt, completion and cached tokens, the price where the product reports one, how many provider calls the turn took, and the model and gateway that answered. The key is absent from older files and read as "nothing was recorded", so the schema version is unchanged.
- **A price is a product's answer, not a protocol's.** `Usage.credit` (a bare double that defaulted to zero) became `Usage.cost` — an amount and the unit the product named — and the field it arrives in is declared on the gateway that prices calls. A product that reports no price now leaves the cost absent instead of zero, so a summed total no longer silently undercounts. Only CodeBuddy reports one today, in `credits`.
- `pu sse URL [--header H] [--post] [--body B] [--format text|json|raw]` reads any `text/event-stream` and prints what arrives. A header repeats, `--format json` is one object per line for a pipe, and `--format raw` is the bytes as sent. It is a general client: the URL, the verb and the headers are the caller's, and nothing is read from `agents.json`.
- `pu check --caps` prints the columns that decide between two models that both work: what each accepts, whether an effort is mandatory (the flag that predicts a refused request), the context a model takes, and the price where the gateway reports one.
- `pu ask --show-usage` prints what the turn cost — prompt, completion and cached tokens, the price where the product reports one, and how many provider calls it took — on stderr. stdout stays the answer.
- `pu agents [--json]` lists the configured agents and marks the one the session names. The chat's `/agents`, `GET /api/agents` and this now build their answer in one place, so the three cannot describe the same configuration differently.
- `pu check [--config PATH]` prints what an `agents.json` resolves to without contacting a provider: the host a gateway supplied, the length an `${ENV}` reference expanded to, the directory a relative `sandbox_root` becomes, and every field this build does not read. A file it cannot load exits 1; a warning is not a failure.
- Peer messaging: a `send_to_peer` tool, `POST /api/peer/message`, and `.pu/peers.json` with `PU_PEER_TOKEN` overriding the shared secret ([docs/configuration.md](docs/configuration.md#peersjson), [docs/web/api.md](docs/web/api.md)).
- A status bar reading the session at the shell's width.
- The Web panel's Session block holds the agent and thinking selects.

### Changed

- **Breaking** — **One flag chooses `pu sse`'s shape, and `pu models` only lists.** `pu sse` took `--json`, `--quiet` and `--raw` as three independent switches, two of which could be given together and the third of which was not a shape at all; it takes `--format text|json|raw` instead, and `--quiet` still narrows the text shape. `pu models` listed the models and also printed one model's `agents.json` entry (`--entry`) or its capabilities and price (`--caps`), which are questions about a model rather than about the list; both flags moved to `pu check`, the command that answers what a configuration resolves to without contacting a provider. A listing is read, a model is checked.
- **The page is served from its directory, not from a list of names.** The server answered `/app.js` because `app.js` appeared in a hardcoded array, so a module added to `web/` and its `<script>` tag was still a `404` until someone remembered a second place. The route now asks the directory, and a name that is a path rather than a file name never reaches it. A new module is a file and a tag.
- **The rules a machine can decide are checked by the suite.** `tests/unit/test_project_rules.cpp` fails on a missing SPDX line, a test file the build does not name, a document nothing links to, a relative link or anchor that resolves to nothing, a `web/*.js` that is shipped but not loaded (or loaded but not shipped, or listed after `app.js`), and a repeated `###` heading in a CHANGELOG section. Each rule was previously a line in CONTRIBUTING that a reviewer had to remember.

- **The CLI has exit codes.** `0` did what it was asked, `1` the invocation or configuration is wrong, `2` the provider refused or could not be reached, `3` the sandbox refused, `4` was interrupted. `pu ask` used to return 0 for a failed turn; it now returns 2, and `pu models --verify` returns 2 when a model it asked did not answer.
- **Diagnostics moved to stderr.** A notice, a usage line and an error are printed on stderr; stdout carries only what the command was asked for, so `pu ask "..." | ...` reads the reply and nothing else.
- A failed turn is printed once. The executor records `error_message` and the front end prints it; both were printing the same line.
- `--prompt ""` is refused as a usage error instead of being sent as a turn.
- `pu <cmd> --help` prints that command's page instead of one page for all of them, and a flag another command owns is refused as unrecognised before anything runs. The whole line was what the parser saw, since which command was typed is only known after parsing; the flags are now held against the command's own page once it is.
- `pu ask` answers 3 when the sandbox refused every tool call the turn made and no answer came back, and 4 when a person interrupted it. A turn that a refusal did not stop keeps answering 0: the model read the refusal and ran something else.
- A turn that could not run because nothing could ask for the approval its commands need answers 1, not 3: the command is fine and the front end is what has to change. A tool result now names that refusal (`refusal: "nobody_to_ask"`) beside the `blocked` flag it already carried.

### Fixed

- A refresh no longer draws the last turn twice: the page has one loader for the transcript and holds the arriving frames until the rebuild finishes.
- The page no longer stops mid-answer. The hold on arriving frames is raised in one place and released on every path, including a timeout, so a rebuild that failed can no longer leave the transcript frozen until a reload.
- A peer could not move a job to `cancelled` already, because `ParseJobState` never yields that state, but `Board::Move` said so only by omission and GCC reported the gap as `-Wswitch`. The state is now refused by name in the same place, so the rule the board documents is the rule the code states.

## 0.5.1

### Changed

- A cancelled turn stores every tool call it never ran as `interrupted` rather than leaving it `pending`, so it no longer blocks `/rewind` or an agent switch. Sessions saved by 0.5.1 that still hold a `pending` tool call are read as written and keep refusing a rewind; start a new session.
- `PU_AGENTS_CONFIG` names an `agents.json` outright, ahead of `./.pu/agents.json` and the user configuration. A path that does not exist is an error rather than a silent fallback.

## 0.5.0

### Changed

- **Breaking**: `backend.type` was renamed to `backend.gateway`, and the old key is no longer read. A config still using `type` fails at load with `Missing gateway in backend: name one of ollama, openai, codebuddy`. Rename the one key per backend; the agent-level `"type": "llm"` is a different field and is unaffected.
- A gateway is a named product rather than a protocol: `deepseek`, `nim` and `ollama-cloud` join `ollama`, `openai` and `codebuddy` in the gateway table, and `pu models --gateway <name>` reads a product's own catalogue.
- `pu models --entry <id>` prints an `agents.json` entry ready to paste. It answers about a model rather than about the list, so from 0.6.0 it is `pu check --entry`.
- Token usage and the context a turn ran against are carried to the Web UI.
