# Configuration

Every field `pu` reads. Where a value belongs to the build rather than to a file (a product's default address, the variable a key is read from), it is a fact of the product descriptors in `src/products/`, not of this document.

## `agents.json`

The file lives in a `.pu/` directory: `./.pu/agents.json` (project) or `~/.pu/agents.json` (user, resolved from `HOME`, which Windows does not set by default). See [Configure](../README.md#quick-start) for a full example.

**Top-level fields**

| Field | Description |
|-------|-------------|
| `serve` | Optional; `{"bind": ..., "port": ...}` for `pu serve`, used for whichever of the two neither the command line nor the environment names. `bind` is the interface the listener sits on, not an address to dial |

One agent at the top level; `name` and `model_binding` are required (a turn, a session and `/model-binding` all name the agent). `pu setup` writes the same shape:

```json
{
  "name": "default",
  "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b" }
}
```

**Agent fields**

| Field | Description |
|-------|-------------|
| `name` | Identifier used by `/model-binding <agent>` and the session |
| `description` | Optional text shown when the agent connects |
| `model_binding` | Required object; see below |
| `security` | Optional; see below |
| `mcp_servers` | Optional; see below |
| `tools` | Optional; which tools this agent has: builtins by name (`bash`, `read_file`, `edit`, `ask_dir`), a whole MCP server as `mcp.<server>`, or one MCP tool as `mcp.<server>.<tool>`. Absent means all of them, so an agent meant to be read-only has to say so. A builtin name this build does not register is refused at load; an `mcp.` name is checked by shape, and a tool the server never serves simply registers nothing |
| `delegation` | Optional; `open` or `closed`, and silence means `closed`. Whether this workspace answers a delegated turn at all: the caller's `delegates` names it, and this field is the workspace's own yes -- both must hold. Anything else is refused at load |
| `delegates` | Optional; the agents this one may hand a turn to, by name. Absent means it may hand a turn to nobody. `pu check` refuses this agent's own name, since the turn that reached it would recurse until a budget stopped it. A name is one child directory name, not a path; `ask_dir` resolves it under this workspace and that directory's `.pu/agents.json` must name the same agent. A file cannot check the directory before the question is asked, so a missing child is refused then, with the file a caller writes to recover |
| `system_prompt` | Optional; this agent's system prompt. It belongs at the agent level, not inside `model_binding` |

**Model binding fields**

| Field | Default | Description |
|-------|---------|-------------|
| `product` | — | Required. One of the rows in [providers.md](providers.md#product-routes); a missing or unknown name is refused rather than defaulted, so a model binding never reaches an address its author did not choose |
| `protocol` | — | Required. Which route this model binding takes. The wizard fills it from the product's default; a missing or empty name is refused. Only a protocol listed by the selected product may be named. An undeclared product/protocol pair is refused when the file is read. The contract is stated under [Model binding and protocol contract](#model-binding-and-protocol-contract) |
| `address` | per route | Base URL; omitted, it falls back to the route's own `default_address`, which the load error and [providers.md](providers.md) both answer. Two routes of one product may sit on different bases, so the default follows the route rather than the product. Editable from the Web page's configure dialog, which writes this key back as typed: `${VAR}` is kept as spelled rather than expanded, and an empty field restores the default rather than pinning an empty address |
| `model` | — | Required |
| `temperature` | `0.7` | |
| `top_p` | unset | Optional nucleus-sampling value; an unset field sends no `top_p` |
| `frequency_penalty` | unset | Optional frequency penalty between -2 and 2; on routes that carry it (currently `chat-completions`), an unset field sends no `frequency_penalty` |
| `presence_penalty` | unset | Optional presence penalty between -2 and 2; on routes that carry it (currently `chat-completions`), an unset field sends no `presence_penalty` |
| `seed` | unset | Optional deterministic seed; an unset field sends no `seed` |
| `stop` | unset | Optional list of stop strings; an unset field sends no `stop` sequence |
| `response_schema` | unset | Optional response schema, sent as `response_format` on protocols that carry it |
| `max_tokens` | unset | A cap on the reply. Unset sends no cap, leaving the provider's own limit to apply. A cap reached while a tool call is being written ends the turn with an error, since half an argument would run the tool on a partial value |
| `reasoning_effort` | `auto` | A canonical reasoning effort: `off`, `minimal`, `low`, `medium`, `high`, `xhigh`, `max` or `ultra`. `auto` sends no control and lets the product and model decide. The product route maps the canonical value to its native vocabulary; `max` and `ultra` are distinct and are never converted into one another. Set it per session with `/reasoning`, the configuration sheet, or `POST /api/settings` with `{"name":"reasoning_effort","value":"low"}`. Only an effort route accepts this key; another route refuses it rather than ignoring it. The contract is in [reasoning-effort.md](design/reasoning-effort.md) |
| `reasoning_budget` | — | The Anthropic `messages` route's reasoning control: a positive number of tokens sent as `thinking.budget_tokens`. A budget is not an effort and is never converted into one. Naming it on another route, or naming `reasoning_effort` on this one, is refused when the model binding is read |
| `context_window` | `8192` | How much context the model holds, in tokens. Advisory: nothing trims a prompt against it and no turn is refused for outgrowing it. The setup wizard writes the model's catalogue window when the listing states one, otherwise `8192`; when the file omits it, the runtime falls back to the catalogue window and then `8192`. It is the figure the Web page's usage reading measures the last reply against. `pu models --detail caps` prints what the product's own catalogue says, which is where a larger number comes from |

The key comes from one fixed environment variable per product (`NVIDIA_API_KEY` for `nim`, `TENCENT_API_KEY` for `workbuddy`), never from the file: an `api_key` entry is refused with the variable to set, and a missing key is refused before the request leaves.

### WorkBuddy

WorkBuddy is a direct upstream; its route, catalogue and entrance contract live in [workbuddy-upstream.md](design/workbuddy-upstream.md).

```json
"model_binding": {
  "product": "workbuddy",
  "protocol": "chat-completions",
  "address": "https://www.workbuddy.cn/v2",
  "model": "deepseek-v4-flash"
}
```

### Asking a directory that is not an agent of yours

`ask_dir` takes one `ask`: a name from `delegates`, a directory relative to this workspace (stays under its sandbox root), or an absolute path to another directory (gated only by the target's `delegation: "open"`). The directory must already carry its own `.pu/agents.json`; nothing creates it, and a child file written by the conversation is not covered by the workspace's own `agents.json` checks. The delegated turn is one hop with no approval gate, governed by the child's own file; [runtime.md](runtime.md#delegation) owns the mechanics and [limitations.md](limitations.md#delegation) the consequences.

`address`, `model`, agent-level `system_prompt`, and the MCP `url`/`headers` values support `${ENV_VAR}` expansion; an unset variable expands to an empty string and logs a warning.

### Dictation on a server of its own

Speech input is a route rather than a model property, and this build ships one: `llamacpp` answers `POST {address}/audio/transcriptions` while a model with an audio projector is loaded. No cloud product's row here states one, so a cloud model binding's microphone button is removed rather than left broken. A model binding can point dictation at a *different* server than the one it chats with — the model that hears need not be the one that reads the turns:

```json
"model_binding": {
  "product": "workbuddy",
  "address": "https://www.workbuddy.cn/v2",
  "model": "deepseek-v4.1-flash",
  "transcription_address": "http://localhost:8099",
  "transcription_path": "/v1/audio/transcriptions",
  "transcription_model": "whisper-1",
  "transcription_api_key": "${AUDIO_API_KEY}"
}
```

| Field | Description |
|-------|-------------|
| `transcription_address` | The server that turns a recording into words. Absent means the chat `address`; naming one dials *that* server, and the page offers its microphone wherever the route answers |
| `transcription_path` | The route on that server. Absent is the product row's route when no address is named (so a bare `llamacpp` model binding needs nothing here); a dedicated address defaults to `/v1/audio/transcriptions` when the page writes the address, and is the file's to state otherwise |
| `transcription_model` | The model decoding the recording, when it is not the one that reads the turns. Absent means `model` |
| `transcription_api_key` | The key the audio server is asked with. Absent means the product's own key |

Speech output mirrors this on `POST {address}/audio/speech` (wav):

| Field | Description |
|-------|-------------|
| `speech_address` | The server that turns the reply's text into speech. Absent means the chat `address` |
| `speech_voice` | The voice the server is asked to speak with. Absent means the server's own default |

Recordings are posted, transcribed and dropped; no audio joins the conversation. `transcription_address`, `transcription_path` and `transcription_api_key` expand `${ENV_VAR}`; `transcription_model` is a model id and is left as written.

### `security`

| Field | Description |
|-------|-------------|
| `sandbox_root` | All file operations are relative to this directory. Empty by default, which means the workspace itself |
| `forbidden_patterns` | Commands containing these substrings are blocked; include `"cd"` so the model cannot change the working directory |
| `max_command_length` | Reject a shell command longer than this many bytes. Defaults to `0`, which disables the check |
| `approval_patterns` | Commands matching one of these wait for the user's approval before they run; the Web UI shows the command with Approve and Deny buttons and an optional note, which reaches the model beside the result. `pu serve` only: the CLI has no channel to ask on, so a matching command there is refused |

### `paging`

What a session keeps of a command's output, and how much of it one page shows. One block, one owner: the pager reads these, and the tool that writes to it obeys them. The shape a page takes is in [paging.md](paging.md).

| Field | Default | Description |
|-------|---------|-------------|
| `page_lines` | `80` | Lines a page shows when the call names no `limit`; a value below 1 is read as 1. Chosen to match about two screens of terminal scrollback |
| `max_lines` | `400` | The most lines one page may show — a larger `limit` is clamped to it. Raised to `page_lines` when set below it |
| `page_bytes` | `16384` | Bytes one page may show. Lines and bytes do not track each other, so a page is bounded by both and a page of packed machine output is cut short by this. Raised to 1024 when set below it |
| `capture_bytes` | `262144` | Bytes of one command's output kept for paging; beyond it the command still runs and the rest is counted rather than kept. Raised to 1024 when set below it |
| `retain_bytes` | `4194304` | Bytes kept across all retained runs; the oldest are dropped first |
| `retain_buffers` | `8` | Runs kept readable. A cursor whose run has been dropped is refused, not pointed at a neighbour |
| `retain_payload_bytes` | `20971520` | Bytes kept across the payloads a message carries — pictures and files, not command output. One bound per payload would let a screenshot evict the log a model is still reading, so this is counted apart from `retain_bytes` |
| `max_image_bytes` | `5242880` | The largest single picture stored. A picture over it is refused when it is attached, rather than sent and failing a round later. Raised to 1024 when set below it |
| `max_audio_bytes` | `33554432` | The largest single recording stored or transcribed — about seventeen minutes of 16 kHz mono PCM. A recording over it is refused with `413` before it is sent anywhere. Raised to 1024 when set below it |
| `max_payload_bytes` | `5242880` | The bound for a payload whose media type is neither a picture nor a recording. The type decides which of the three applies, read from the top-level type alone: `image/*` uses `max_image_bytes`, `audio/*` and `video/*` use `max_audio_bytes`, anything else lands here. Raised to 1024 when set below it |

The budget buys lines for the end the call asked for, so a model reading a log can size `capture_bytes` for it without that costing a file's opening bytes.

**`mcp_servers`**

Each entry is a stdio subprocess or an HTTP endpoint, selected by whether `url` is set. `mcp_servers` sits inside an agent, beside `model_binding`.

```json
{"name": "filesystem", "command": "npx", "args": ["-y", "@modelcontextprotocol/server-filesystem", "/tmp"]}
{"name": "remote-fs", "url": "https://mcp.example.com/mcp", "headers": {"Authorization": "Bearer ${MCP_API_TOKEN}"}}
```

| Field | Description |
|-------|-------------|
| `name` | Display name for the MCP server |
| `command` / `args` | Executable and arguments to launch (stdio only) |
| `url` / `headers` | Remote streamable-HTTP endpoint and optional headers (e.g. `Authorization`) |

### Reading it back: `pu check`

`pu check [--config PATH]` prints resolved values (env expansion, route default address, relative `sandbox_root`) without contacting a provider. Unknown fields and load failures exit `1`; see [errors.md](errors.md).

### Writing it the first time: `pu setup`

`pu setup` prompts for product, protocol, URL, model and key variable, then writes `./.pu/agents.json` (prompts to stderr, never replaces an existing file, `^C`/`^D` writes nothing, blank model refused, listing failure non-fatal). It never uses raw mode, so the reader's keymap, history and screen reader keep working. `pu ask`, `pu chat` and `pu serve` run it when no configuration exists and a terminal is attached; otherwise they report "Configuration file not found". See [commands.md](commands.md) for the command surface.

## Model binding and protocol contract

`product`, `protocol` and `model` are required; there is no absent or empty-string protocol default. An empty `address` falls back to the route's `default_address`. See [layout.md](layout.md#product-route-and-protocol) and [web/api.md](web/api.md#model-binding).

## Environment Variables

| Variable | Purpose |
|----------|---------|
| `PU_AGENTS_CONFIG` | Names the `agents.json` to load, ahead of `./.pu/agents.json` and `~/.pu/agents.json`. A path that does not exist is an error rather than a fallback |
| `PU_HOME` | Moves the log directory (default `<workspace>/.pu/logs/`). Only logs follow it: `session.json` lives in the workspace's `.pu/`, and `agents.json` in that workspace's `.pu/` or `~/.pu/` |
| `PU_LOG_LEVEL` | File log level: `trace`, `debug`, `info`, `warn`, `error`, `critical` |
| `PU_LOG_JSON=1` | Enable structured JSON logging |
| `PU_WEB_DIR` | Directory served as the Web UI for `pu serve`. Ahead of `<executable>/web`, the install location under `<executable>/../share/pu/web`, and `./web` |
| `PU_SERVE_BIND` | Overrides the Web server bind address for `pu serve` (default `127.0.0.1`) |
| `PU_SERVE_PORT` | Overrides the Web server port for `pu serve` (default `8080`) |

## Logging

Console logs `error`/`critical`; the file gets `PU_LOG_LEVEL` (default `info`) at `<data-dir>/logs/pu.log`, rotating at 5MB with 3 files. `<data-dir>` is `$PU_HOME` or the target workspace's `.pu/` (`pu -C /tmp/proj` writes `/tmp/proj/.pu/logs/pu.log`), including for `pu setup`.

The async logger reuses a single per-process thread pool across `Runtime` instances.

