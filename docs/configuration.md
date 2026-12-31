# Configuration

Every field `pu` reads. Where a value belongs to the build rather than to a file — a product's
default address, the variable a key is read from — it is a fact of the product descriptors in
`src/products/`, not of this document.

## `agents.json`

`./.pu/agents.json` (project) or `~/.pu/agents.json` (user, resolved from `HOME`, which Windows
does not set by default). One agent at the top level, `name` and `model_binding` required; a
turn, a session and `/model-binding` all name the agent. Top level also carries `serve`
(`{"bind", "port"}` for `pu serve`, used for whichever of the two neither the command line nor
the environment names — `bind` is the interface the listener sits on, not an address to dial).

| Agent field | |
| :---------- | :--- |
| `name` | Identifier used by `/model-binding <agent>` and the session |
| `description` | Optional text shown when the agent connects |
| `model_binding` | Required object; see below |
| `security`, `mcp_servers`, `paging`, `payloads` | Optional blocks; see below |
| `tools` | Which tools this agent has: builtins by name (`bash`, `read_file`, `edit`, `ask_dir`), a whole MCP server as `mcp.<server>`, or one MCP tool as `mcp.<server>.<tool>`. Absent means all of them, so a read-only agent has to say so. A builtin this build does not register is refused at load; an `mcp.` name is checked by shape, and a tool the server never serves registers nothing |
| `delegation` | `open` or `closed`, silence meaning `closed`: whether this workspace answers a delegated turn at all. Both this and the caller's `delegates` must hold, and anything else is refused at load |
| `delegates` | The agents this one may hand a turn to, by name; absent means nobody. `pu check` refuses this agent's own name, since the turn that reached it would recurse until a budget stopped it. A name is one child directory name, not a path |
| `system_prompt` | This agent's system prompt. It belongs at the agent level, not inside `model_binding` |

The key comes from one fixed environment variable per product (`NVIDIA_API_KEY` for `nim`,
`TENCENT_API_KEY` for `workbuddy`), never from the file: an `api_key` entry is refused with the
variable to set, and a missing key is refused before the request leaves.

`address`, `model`, agent-level `system_prompt`, and the MCP `url`/`headers` values support
`${ENV_VAR}` expansion; an unset variable expands to an empty string and logs a warning.

### Model binding fields

`product`, `protocol` and `address` are required, with no absent or empty-string default for
any of them; an undeclared product/protocol pair is refused when the file is read, so a model
binding never dials an address its author did not choose. See
[layout.md](layout.md#product-route-and-protocol).

Sampling settings are all optional and an unset field sends no key: `temperature` (0–2),
`top_p`, `frequency_penalty` and `presence_penalty` (-2–2, carried by `chat-completions` only),
`seed`, `stop` (a list of strings), `response_schema` (sent as `response_format`), `max_tokens`
(a cap reached while a tool call is being written ends the turn with an error, since half an
argument would run the tool on a partial value), and `context_window`.

`context_window` is advisory: nothing trims a prompt against it and no turn is refused for
outgrowing it. The setup wizard writes the 1M default; at runtime the value is read from
`agents.json`, and it is the figure the Web page's usage reading measures the last reply
against. `pu models --detail caps` prints what the product's own catalogue says, which is
where a larger number comes from.

`reasoning_effort` (`auto` by default) is a canonical effort — `off`, `minimal`, `low`,
`medium`, `high`, `xhigh`, `max`, `ultra` — which the product route maps to its native
vocabulary; `max` and `ultra` are distinct and never converted into one another. `auto` sends
no control. `reasoning_budget` is the `messages` route's control instead: a positive token
count sent as `thinking.budget_tokens`. A budget is not an effort and is never converted into
one. Either key on the other's route, or on a route that carries neither, is refused when the
binding is read rather than ignored. The contract is in
[reasoning-effort.md](design/reasoning-effort.md).

### `security`

| Field | |
| :---- | :--- |
| `sandbox_root` | All file operations are relative to this directory; empty means the workspace itself |
| `forbidden_patterns` | Commands containing these substrings are blocked; include `"cd"` so the model cannot change the working directory |
| `max_command_length` | Reject a shell command longer than this many bytes; `0` disables the check |
| `approval_patterns` | Commands matching one of these wait for approval — the Web UI shows Approve and Deny buttons and an optional note that reaches the model beside the result. `pu serve` only: the CLI has no channel to ask on, so a matching command there is refused |

### `paging`

What a session keeps of a command's output, and how much of it one page shows. One block, one
owner: the pager reads these and the tool that writes to it obeys them. The shape a page takes
is in [paging.md](paging.md).

### `payloads`

What a message may carry as attachments. The pager holds these bytes apart from command output,
so the two budgets cannot evict each other.

| Field | Default | |
| :---- | :------ | :--- |
| `paging.page_lines` | `80` | Lines a page shows when the call names no `limit`; about two screens of scrollback |
| `paging.max_lines` | `400` | The most lines one page may show — a larger `limit` is clamped to it |
| `paging.page_bytes` | `16384` | Lines and bytes do not track, so a page is bounded by both and packed machine output is cut short by this |
| `paging.capture_bytes` | `262144` | Bytes of one command's output kept; beyond it the command still runs and the rest is counted rather than kept |
| `paging.retain_bytes` | `4194304` | Bytes kept across all retained runs; the oldest are dropped first |
| `paging.retain_buffers` | `8` | Runs kept readable. A cursor whose run was dropped is refused, not pointed at a neighbour |
| `payloads.retain_payload_bytes` | `20971520` | Bytes kept across the payloads a message carries — pictures and files, not command output. One bound per payload would let a screenshot evict the log a model is still reading |
| `payloads.max_image_bytes` | `5242880` | The largest single picture stored; over it is refused when attached rather than sent and failing a round later |
| `payloads.max_audio_bytes` | `33554432` | The largest single recording stored or transcribed, about seventeen minutes of 16 kHz mono PCM; over it is `413` before it is sent anywhere |
| `payloads.max_payload_bytes` | `5242880` | The bound for any payload whose media type is neither, decided from the top-level type alone: `image/*` uses the image bound, `audio/*` and `video/*` the audio bound, anything else lands here |

The budget buys lines for the end the call asked for, so a model reading a log can size
`capture_bytes` for it without that costing a file's opening bytes. `page_lines` below 1 is
read as 1, and every one of the other bounds is raised to its floor (1024, or `page_lines` for
`max_lines`) when set below it.

### `mcp_servers`

Each entry is a stdio subprocess or an HTTP endpoint, selected by whether `url` is set; it sits
inside an agent, beside `model_binding`. `name` is the display name, `command`/`args` launch
the child (stdio only), and `url`/`headers` name the remote streamable-HTTP endpoint with
optional headers such as `Authorization`.

### Dictation on a server of its own

Speech input is a route rather than a model property, and this build ships one: `llamacpp`
answers `POST {address}/audio/transcriptions` while a model with an audio projector is loaded.
No cloud product's row states one, so a cloud model binding's microphone button is removed
rather than left broken. A model binding can point dictation at a *different* server than the
one it chats with — the model that hears need not be the one that reads the turns.

| Field | |
| :---- | :--- |
| `address` | The server that turns a recording into words. Absent means the chat `address`; naming one dials *that* server, and the page offers its microphone wherever the route answers. Shared across model bindings |
| `path` | The route on that server. Absent is the product row's route when no dedicated address is named (so a bare `llamacpp` binding needs nothing here); a dedicated address states its own path |
| `model` | The model decoding the recording, when it is not the chat model |
| `api_key` | The key the audio server is asked with as a Bearer token; absent means no key is sent |

Speech output mirrors this on `POST {address}/audio/speech` (wav), through `speech_address`
(absent means the chat `address`) and `speech_voice` (absent means the server's own default).
Recordings are posted, transcribed and dropped; no audio joins the conversation.

## Environment variables

| Variable | |
| :------- | :--- |
| `PU_AGENTS_CONFIG` | Names the `agents.json` to load, ahead of `./.pu/agents.json` and `~/.pu/agents.json`. A path that does not exist is an error rather than a fallback |
| `PU_HOME` | Moves the log directory (default `<workspace>/.pu/logs/`). Only logs follow it: `session.json` lives in the workspace's `.pu/`, and `agents.json` in that workspace's `.pu/` or `~/.pu/` |
| `PU_LOG_LEVEL` | File log level: `trace`, `debug`, `info`, `warn`, `error`, `critical` |
| `PU_LOG_JSON=1` | Enable structured JSON logging |
| `PU_WEB_DIR` | Directory served as the Web UI for `pu serve`, ahead of `<executable>/web`, the install location under `<executable>/../share/pu/web`, and `./web` |
| `PU_SERVE_BIND`, `PU_SERVE_PORT` | Override the Web server bind address (`127.0.0.1`) and port (`8080`) for `pu serve` |

Console logs `error`/`critical`; the file gets `PU_LOG_LEVEL` (default `info`) at
`<data-dir>/logs/pu.log`, rotating at 5MB with 3 files, where `<data-dir>` is `$PU_HOME` or the
target workspace's `.pu/` (`pu -C /tmp/proj` writes `/tmp/proj/.pu/logs/pu.log`), including for
`pu setup`. The async logger reuses a single per-process thread pool across `Runtime`
instances.

## Reading it back and writing it the first time

`pu check [--config PATH]` prints resolved values (env expansion, route default address,
relative `sandbox_root`) without contacting a provider. Unknown fields and load failures exit
`1`; see [errors.md](errors.md).

`pu setup` prompts for product, protocol, URL, model and key variable, then writes
`./.pu/agents.json` (prompts to stderr, never replaces an existing file, `^C`/`^D` writes
nothing, blank model refused, listing failure non-fatal). It never uses raw mode, so the
reader's keymap, history and screen reader keep working. `pu ask`, `pu chat` and `pu serve` run
it when no configuration exists and a terminal is attached; otherwise they report
"Configuration file not found". See [commands.md](commands.md) for the command surface.
