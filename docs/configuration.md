# Configuration

Every field `pu` reads. Where a value belongs to the build rather than to a file (a product's default address, the variable a key is read from), it is a fact of the product descriptors in `src/products/`, not of this document.

## `agents.json`

The file lives in a `.pu/` directory: `./.pu/agents.json` (project) or `~/.pu/agents.json` (user, resolved from `HOME`, which Windows does not set by default). See [Configure](../README.md#quick-start) for a full example.

**Top-level fields**

| Field | Description |
|-------|-------------|
| `name` | Required; what identifies this agent in `pu check`, `/model-binding` and the session |
| `serve` | Optional; `{"bind": ..., "port": ...}` for `pu serve`, used for whichever of the two neither the command line nor the environment names. `bind` is the interface the listener sits on, not an address to dial |

The file describes one agent. The fields below are that agent's, at the top level of the file; `model_binding` is the one that must be there.

**One agent, no table**

```json
{
  "name": "default",
  "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b" }
}
```

`name` is required: a turn, a session and a `/model-binding` all name the agent they mean, and a file that does not name itself leaves nothing to name. A file with no `model_binding` is refused with `Missing model_binding`: it describes an agent, and the model binding is the part a turn cannot be sent without.

`pu setup` writes this form, so a workspace configured by hand and one configured by the wizard are the same shape.

**Agent fields**

| Field | Description |
|-------|-------------|
| `name` | Identifier used by `/model-binding <agent>` and the session |
| `description` | Optional text shown when the agent connects |
| `model_binding` | Required object; see below |
| `security` | Optional; see below |
| `mcp_servers` | Optional; see below |
| `tools` | Optional; which tools this agent has: builtins by name (`bash`, `write_file`, `read_file`, `ask_dir`), a whole MCP server as `mcp.<server>`, or one MCP tool as `mcp.<server>.<tool>`. Absent means all of them, so an agent meant to be read-only has to say so. A builtin name this build does not register is refused at load; an `mcp.` name is checked by shape, and a tool the server never serves simply registers nothing |
| `delegation` | Optional; `open` or `closed`, and silence means `closed`. Whether this workspace answers a delegated turn at all: the caller's `delegates` names it, and this field is the workspace's own yes -- both must hold. Anything else is refused at load |
| `delegates` | Optional; the agents this one may hand a turn to, by name. Absent means it may hand a turn to nobody. `pu check` refuses this agent's own name, since the turn that reached it would recurse until a budget stopped it. A name is one child directory name, not a path; `ask_dir` resolves it under this workspace and that directory's `.pu/agents.json` must name the same agent. A file cannot check the directory before the question is asked, so a missing child is refused then, with the file a caller writes to recover |
| `system_prompt` | Optional; this agent's system prompt. It belongs at the agent level, not inside `model_binding` |

**Model binding fields**

| Field | Default | Description |
|-------|---------|-------------|
| `product` | — | Required. One of the rows in [providers.md](providers.md#product-routes); a missing or unknown name is refused rather than defaulted, so a model binding never reaches an address its author did not choose |
| `protocol` | — | Required. Which route this model binding takes. The wizard fills it from the product's default; a missing or empty name is refused. Only a protocol listed by the selected product may be named. A product's row supplies its address, catalogue, headers and billing; the protocol supplies its path and format. An undeclared product/protocol pair is refused when the file is read. The contract is stated under [Model binding and protocol contract](#model-binding-and-protocol-contract) |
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
| `context_window` | unset | How much context the model holds, in tokens. Advisory: nothing trims a prompt against it and no turn is refused for outgrowing it. It is the only figure the Web page's usage reading measures the last reply against, so a model without it shows the count alone with no hairline under it. `pu models --detail caps` prints what the product's own catalogue says, which is where a number to write here comes from |

The key is read from one fixed environment variable per product, named for who issues it — `NVIDIA_API_KEY` for `nim`, `TENCENT_API_KEY` for `workbuddy` — and the file never holds one. A file that names `api_key` is refused, and the refusal names the variable to set. A product that reads a key and has none is refused before the request leaves, by the same name.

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

`ask_dir` takes one `ask`: a name from the table's `delegates`, a **directory relative to this one**, or an **absolute path to a directory elsewhere**. The second and third forms reach a `.pu/` this workspace does not own — its own agents table, its own session, its own sandbox — which is what makes them useful for a sub-agent created mid-conversation or a workspace sitting beside this one.

The directory must already carry its own `.pu/agents.json`; nothing creates it. A relative path stays under this workspace's sandbox root; an absolute path reaches outside this tree and is gated only by the target's own `delegation: "open"`. The turn is one hop: the child's toolbox never registers `ask_dir`. A tool that needs approval fails inside a child, because the delegated `Runtime` has no approval gate. Its sandbox is its own, taken from its own table.

The child's `.pu/agents.json` may be written by the conversation that asks it. That is the point of the tool and also what its trust is worth: it is a file for this conversation, not a reviewed policy. It is also not covered by the built-in `agents.json` checks that `pu` runs against the workspace's own table, so a malformed child file fails at the refusal, not at load. See [runtime.md](runtime.md#delegation) for the mechanics and [limitations.md](limitations.md#delegation) for the consequences.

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

Speech output is the same shape mirrored, and the route is the OpenAI one rather than a product row: the model binding's `speech_address` (absent means the chat `address`) is asked `POST {address}/audio/speech` with a reply's text and answers wav. `speech_voice` names a voice when the server offers more than one; absent means the server's own default:

| Field | Description |
|-------|-------------|
| `speech_address` | The server that turns the reply's text into speech. Absent means the chat `address` |
| `speech_voice` | The voice the server is asked to speak with. Absent means the server's own default |

The recording is posted, turned into text, and dropped: nothing is stored and no audio joins the conversation. `transcription_address`, `transcription_path` and `transcription_api_key` expand `${ENV_VAR}` like the other addresses; `transcription_model` is a model id and is left as written.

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
| `max_audio_bytes` | `33554432` | The largest single recording stored or transcribed — about seventeen minutes of 16 kHz mono PCM. Kept apart from `max_image_bytes` because the two differ by an order of magnitude and one number serving both would have to be chosen for the larger. A recording over it is refused with `413` before it is sent anywhere. Raised to 1024 when set below it |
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

`agents.json` is not the values that run: `${ENV}` is expanded, a product may supply the address a binding did not name, and a relative `sandbox_root` is resolved against the workspace. `pu check [--config PATH]` prints the resolved values without contacting a provider.

The command exits `1` when the file cannot be loaded, including when a field this build does not read appears in it; the refusal names the field. The status table is in [errors.md](errors.md).

### Writing it the first time: `pu setup`

`pu setup` asks for product, protocol, URL, model and key variable, then writes `./.pu/agents.json`. It uses the same shell-prompt shape everywhere: the default is shown in brackets and a blank line takes it. It never uses raw mode, so the reader's own keymap, history and screen reader keep working; `^C` or `^D` abandons the wizard and writes nothing.

A listing failure is not fatal because the model can be typed. A blank model is refused. Prompts go to stderr and an existing file is never replaced. `pu ask`, `pu chat` and `pu serve` with no configuration and a terminal attached run the same wizard before the command; a run with no terminal gets the usual "Configuration file not found". The command surface is owned by [commands.md](commands.md); this section only states how the configuration file is produced.

## Model binding and protocol contract

A model binding always names one concrete protocol. There is no absence state and no empty-string default. `product`, `protocol` and `model` are required; an empty `address` means the product's route supplies its own. A missing or empty `protocol` is refused. Configuration writers always write a protocol, and runtime continuation fingerprints name one. The Web API contract is in [web/api.md](web/api.md#model-binding).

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

The console shows only `error` and `critical`; the file gets `PU_LOG_LEVEL` (default `info`) and goes to `<data-dir>/logs/pu.log`, rotating at 5MB and keeping 3 files.

The data directory is `$PU_HOME` when it is set, and otherwise the workspace's `.pu/`. It is the workspace this run is about, not the directory the shell happened to be in: `pu -C /tmp/proj` writes `/tmp/proj/.pu/logs/pu.log`. `pu setup` logs too, since the one thing worth reading afterwards is why a file was refused or where it was written.

The writer behind the file is an async logger on a single thread pool. That pool is created once per process and never replaced, so a second `Runtime` — a retried server, a second `pu serve` in the same process — builds a new logger on the pool the first one is still writing through. Rebuilding the pool instead would leave the earlier logger posting into a queue that no longer exists.

