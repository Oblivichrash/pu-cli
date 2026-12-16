# Configuration

Every field `pu` reads. Where a value belongs to the build rather than to a file (a vendor's default address, the variable a key is read from), it is a fact of the vendor table in `src/llm/vendor_table.cpp`, not of this document.

## `agents.json`

The file lives in a `.pu/` directory: `./.pu/agents.json` (project) or `~/.pu/agents.json` (user, resolved from `HOME`, which Windows does not set by default). See [Configure](../README.md#configuration) for a full example.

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
  "model_binding": { "vendor": "ollama", "protocol": "ollama-native", "model": "qwen2.5:0.5b" }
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
| `vendor` | — | Required. One of the rows in [providers.md](providers.md#which-provider-a-request-reaches); a missing or unknown name is refused rather than defaulted, so a model binding never reaches an address its author did not choose |
| `protocol` | — | Required. Which route this model binding takes. The wizard fills it from the vendor's default; a missing or empty name is refused. Any protocol this build knows can be named for any product. A product's row supplies its address, catalogue, headers and billing; the protocol supplies its path and format. The contract is stated under [Model binding and protocol contract](#model-binding-and-protocol-contract) |
| `address` | per route | Base URL; omitted, it falls back to the route's own `default_address`, which the load error and [providers.md](providers.md) both answer. Two routes of one product may sit on different bases, so the default follows the route rather than the product. Editable from the Web page's configure dialog, which writes this key back as typed: `${VAR}` is kept as spelled rather than expanded, and an empty field restores the default rather than pinning an empty address |
| `model` | — | Required |
| `temperature` | `0.7` | |
| `max_tokens` | unset | A cap on the reply. Unset sends no cap, leaving the provider's own limit to apply. A cap reached while a tool call is being written ends the turn with an error, since half an argument would run the tool on a partial value |
| `thinking` | `auto` | A word the model itself answers, sent unchanged; `auto` sends nothing and lets the vendor decide, and the old word `default` is refused. Which words a model answers is its own answer: `/api/catalogue` names them per model, the Web sheet offers `auto` beside exactly those words for models that can be answered without a level and lists `none` only when the model does, and a level the model does not list is refused by the vendor with its own reason. Set it per session with `/thinking`, the Web header, or `POST /api/settings` with `{"name":"thinking","value":"low"}`. Only a route that has a thinking field reads this key, and a route that does not refuses it rather than ignoring it |
| `thinking_budget` | — | The `messages` route's only way to think: the tokens set aside for reasoning, sent unchanged as `thinking.budget_tokens`. This api has no words for how hard to think, so the route takes a number and no level; naming `thinking` on it, or naming this key anywhere else, is refused when the model binding is read |
| `context_window` | unset | How much context the model holds, in tokens. Advisory: nothing trims a prompt against it and no turn is refused for outgrowing it. It is the only figure the Web page's usage reading measures the last reply against, so a model without it shows the count alone with no hairline under it. `pu models --detail caps` prints what the vendor's own catalogue says, which is where a number to write here comes from |

The key is the vendor's own environment variable — `TENCENT_API_KEY` for `tencent`, `NVIDIA_API_KEY` for `nvidia` — and the file never holds one. A file that names `api_key` is refused, and the refusal names the variable to set. A vendor that reads a key and has none is refused before the request leaves, by the same name.

### Asking a directory that is not an agent of yours

`ask_dir` takes one `ask`: a name from the table's `delegates`, a **directory relative to this one**, or an **absolute path to a directory elsewhere**. The second and third forms reach a `.pu/` this workspace does not own — its own agents table, its own session, its own sandbox — which is what makes them useful for a sub-agent created mid-conversation or a workspace sitting beside this one.

Three things are true of it, and the first is the one that surprises:

- **The directory must already carry its own `.pu/agents.json`.** Nothing creates it: a directory without one is refused, not configured on the fly. The refusal names the file and the shape to write, so the recovery is one `write_file` followed by the same question again.
- **A relative path is under here.** It is resolved against this workspace's sandbox root and must stay inside it. An absolute path names a directory this workspace does not own; there the target's own `.pu/agents.json` is the boundary, so the caller does not have to keep a delegate inside its own tree. The trade-off is deliberate: a path the caller's table does not name is a directory the model chose, and the only thing stopping it is the target's own `delegation: "open"`.
- **The turn is one hop.** The delegated agent has no `ask_dir` of its own, so a question cannot travel further than the agent it was handed to. This is the current implementation rather than a depth limit to tune: the child's toolbox simply never registers the tool, so nothing would carry over to a second hop.
- **A tool that needs approval fails inside a child.** A delegated `Runtime` has no approval gate, so any call its own `approval_patterns` cover comes back `kNobodyToAsk` even with a user at the page: the gate belongs to the parent's toolbox. A tool you expect to be approved is not available to a sub-agent, and there is no flag that changes that. See [limitations.md](limitations.md) for why the boundary is drawn there.

Its sandbox is its own, taken from its own table, so what it may read is decided there and not here; a sub-agent whose table is wider than the parent's is a decision its `.pu/` made.

The `.pu/agents.json` a sub-agent reads is written by the conversation that asks it, which is the point of the tool and also what its trust is worth: it is a file for this conversation, not a reviewed policy. It is created by `write_file` and means nothing outside the turn that wrote it, so do not treat a child's file as evidence that a repository agreed to anything. It is also not covered by the built-in `agents.json` checks that `pu` runs against the workspace's own table, so a malformed child file fails at the refusal, not at load.

`tencent` is the direct WorkBuddy / Tencent upstream, and this build currently carries one route for it: `chat-completions` at `/chat/completions` on the base URL, with the CodeBuddy header set. The base URL is a *base*, not the full chat URL: the vendor default is `https://copilot.tencent.com/v2`, and the request goes to `https://copilot.tencent.com/v2/chat/completions`. Its catalogue is the product's own `/v3/config`, read into the same `capabilities` the Web sheet uses; its supported models are the account's, so a request naming one the account may not use is answered by the vendor itself.

The current domestic entrance is `https://www.workbuddy.cn`, with `https://copilot.tencent.com` as a trusted alternate and `https://wb.tencentbuddy.com` as a fallback. Anthropic Messages and OpenAI Responses are protocol targets for `tencent` routes that translate into the upstream chat flow; they are not current behavior. See [tencent-workbuddy-upstream.md](design/tencent-workbuddy-upstream.md) for the upstream facts and migration order.

```json
"model_binding": {
  "vendor": "tencent",
  "protocol": "chat-completions",
  "address": "https://copilot.tencent.com/v2",
  "model": "deepseek-v4-flash"
}
```

`address`, `model`, agent-level `system_prompt`, and the MCP `url`/`headers` values support `${ENV_VAR}` expansion; an unset variable expands to an empty string and logs a warning.

**Dictation on a server of its own**

Speech input is a route rather than a model property, and this build ships one: `llamacpp` answers `POST {address}/audio/transcriptions` while a model with an audio projector is loaded. No cloud vendor's row here states one, so a cloud model binding's microphone button is removed rather than left broken. A model binding can point dictation at a *different* server than the one it chats with — the model that hears need not be the one that reads the turns:

```json
"model_binding": {
  "vendor": "tencent",
  "address": "https://copilot.tencent.com/v2",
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
| `transcription_path` | The route on that server. Absent is the vendor row's route when no address is named (so a bare `llamacpp` model binding needs nothing here); a dedicated address defaults to `/v1/audio/transcriptions` when the page writes the address, and is the file's to state otherwise |
| `transcription_model` | The model decoding the recording, when it is not the one that reads the turns. Absent means `model` |
| `transcription_api_key` | The key the audio server is asked with. Absent means the vendor's own key |

Speech output is the same shape mirrored, and the route is the OpenAI one rather than a vendor row: the model binding's `speech_address` (absent means the chat `address`) is asked `POST {address}/audio/speech` with a reply's text and answers wav. `speech_voice` names a voice when the server offers more than one; absent means the server's own default:

| Field | Description |
|-------|-------------|
| `speech_address` | The server that turns the reply's text into speech. Absent means the chat `address` |
| `speech_voice` | The voice the server is asked to speak with. Absent means the server's own default |

The recording is posted, turned into text, and dropped: nothing is stored and no audio joins the conversation. `transcription_address`, `transcription_path` and `transcription_api_key` expand `${ENV_VAR}` like the other addresses; `transcription_model` is a model id and is left as written.

**`security`**

| Field | Description |
|-------|-------------|
| `sandbox_root` | All file operations are relative to this directory. Empty by default, which means the workspace itself |
| `forbidden_patterns` | Commands containing these substrings are blocked; include `"cd"` so the model cannot change the working directory |
| `max_command_length` | Reject a shell command longer than this many bytes. Defaults to `0`, which disables the check |
| `approval_patterns` | Commands matching one of these wait for the user's approval before they run; the Web UI shows the command with Approve and Deny buttons and an optional note, which reaches the model beside the result. `pu serve` only: the CLI has no channel to ask on, so a matching command there is refused |

**`paging`**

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

`agents.json` is not the values that run. Three steps stand between the two and none of them shows anywhere: `${ENV}` is expanded, a vendor supplies the address a model binding did not name, and a relative `sandbox_root` is resolved against the workspace. Each can be wrong while the file looks right — an unset variable becomes an empty key that the provider answers with 401, and a address that came from the wrong vendor fails as a refused connection.

`pu check [--config PATH]` prints the resolved values without contacting a provider:

```bash
pu check                          # ./.pu/agents.json, then ~/.pu/agents.json
pu check --config /tmp/other.json
```

```
config  /home/me/.pu/agents.json

workspace  /home/me/work
agent      fast
session  /home/me/work/.pu/session.json
  names  fast

fast
  vendor      tencent
  address         https://copilot.tencent.com/v2   (default for this vendor)
  model        deepseek-v4.1-flash
  api_key      (from TENCENT_API_KEY: set, 59 characters)
  thinking     auto
  context      250000
  sandbox      /home/me/work
  forbids      'X1', 'X2'
```

A session naming an agent the file does not name is reported as a warning. The file has one agent, so the next turn uses that one and the session is corrected rather than the file (see [runtime.md](runtime.md#single-session-auto-persistence)).

The command exits `1` when the file cannot be loaded, including when a field this build does not read appears in it; the refusal names the field. The status table is in [errors.md](errors.md).

### Writing it the first time: `pu setup`

A workspace with no `agents.json` has nothing a turn can be sent with, and three of the facts the file holds — vendor, address, model — are the reader's own account rather than anything this build can guess. `pu setup` asks for them and writes the file:

```
No agents.json here yet. Three questions and this workspace is ready.

Which vendor?
  1) ollama
  2) ollama-cloud
  3) openai
  4) deepseek
  5) nvidia
  6) tencent
  7) llamacpp
  8) anthropic

Vendor [ollama]:
URL [http://localhost:11434]:
What this vendor offers:
  1) qwen2.5:0.5b          tools max-in=32768
  2) llama3.1:8b           tools max-in=131072

Model (number or id): 1
Wrote .pu/agents.json
```

The menu is the vendor table itself, in the order it is written, so a vendor added to `src/llm/vendor_table.cpp` is one the first run offers — `ollama-cloud`, `deepseek` and `nvidia` were missing from a hand-maintained list of four. The list names the products and nothing else: which variable holds a vendor's key is a question the next prompt answers, and printing it twice made the menu a paragraph where a list was wanted.

The vendor prompt shows the first entry as its default, so `<enter>` takes it and a name or number typed instead replaces it.

Every question follows the same shape, and it is the shape a shell prompt has: the default is shown in brackets after the question, a blank line takes it, and anything typed is the answer. `URL [http://localhost:11434]:` is also what a script sees, so the answers a script gives are the answers a reader gives. The terminal is never put in a mode of its own — no raw mode, no line editing here — so the reader's own keymap, history and screen reader all work as they do everywhere else on the machine. `^C` or `^D` abandons the wizard, which writes nothing.

It asks in the order a reader can answer: the vendor first, because it decides both the default address and whether a key is needed at all; then the URL, where blank means the vendor's own; then the key, asked for every vendor because every one of them names a variable to read it from. The catalogue is then fetched with the answers so far and printed with numbers beside what the catalogue says about each model — the same capability line `pu models --caps` prints, including `tools`, `images`, `reasoning`, a forced `effort`, and the input window. A model the catalogue says nothing about is marked `(nothing stated)` rather than left blank, because a blank column reads as one that failed to print. The number is a keystroke where the id would be a spelling.

The key question names the variable the vendor reads, and blank there means that variable: the catalogue is listed with it, and the written file names no key at all, so the secret stays in the environment where it already was. A variable that is unset is refused only where the vendor cannot answer without a key — `openai` and its siblings — because nothing would answer the question then and the turn would fail on its first request somewhere far from this prompt. A server a reader runs themselves is different: `llamacpp` and `ollama` may have been started with a key or without, so a blank answer there is a valid file rather than a mistake, and the question says as much (`API key (optional; ...)`). A key typed in is written to the file.

A listing that fails is not the end of the run: the model can be typed, which is what a machine with no route to the vendor needs. A blank model is refused, because there is nothing to write. Prompts go to stderr and the file is written to `./.pu/agents.json` — the same single-agent form shown above — and an existing file is never replaced.

**The first run asks these questions itself.** `pu ask`, `pu chat` or `pu serve` with no configuration and a terminal attached runs the same wizard before the command, so the command that needed a file runs against the one just written, once, with no second invocation. A run with no terminal — a script, a pipe, CI — is asked nothing and gets the usual "Configuration file not found"; a wizard cannot read a keyboard that is not there. `pu setup` is the explicit way to ask for the questions when a file already exists or when the answer must be written by hand.

## Model binding and protocol contract

A model binding always names one concrete protocol. There is no absence state and no empty-string default. `vendor`, `protocol` and `model` are required; an empty `address` means the vendor's route supplies its own. A missing or empty `protocol` is refused.

For the Web API, `GET /api/model-binding` always returns a concrete `protocol`. `POST /api/model-binding` requires `vendor`, `protocol` and `model`; the server never inherits or infers one, and a wizard only supplies the default the client then sends. `GET /api/catalogue?vendor=<name>&protocol=<name>` requires both names and echoes the protocol it answered; catalogue caches are keyed by vendor and protocol. `GET /api/vendors` carries `default_protocols` beside `vendors` and `routes`, so the UI reads a map instead of treating route order as a contract. Configuration writers always write a protocol, runtime continuation fingerprints name one, and Web drafts carry one even when the protocol field is hidden.

## Environment Variables

| Variable | Purpose |
|----------|---------|
| `PU_AGENTS_CONFIG` | Names the `agents.json` to load, ahead of `./.pu/agents.json` and `~/.pu/agents.json`. A path that does not exist is an error rather than a fallback |
| `PU_HOME` | Moves the log directory (default `<workspace>/.pu/logs/`). Only logs follow it: `session.json` lives in the workspace's `.pu/`, and `agents.json` in that workspace's `.pu/` or `~/.pu/` |
| `PU_LOG_LEVEL` | File log level: `trace`, `debug`, `info`, `warn`, `error`, `critical` |
| `PU_LOG_JSON=1` | Enable structured JSON logging |
| `PU_WEB_DIR` | Directory served as the Web UI for `pu serve`. Ahead of the page directory that ships with the binary, which is found under the executable's own prefix, then `./web` and the system install locations |
| `PU_SERVE_BIND` | Overrides the Web server bind address for `pu serve` (default `127.0.0.1`) |
| `PU_SERVE_PORT` | Overrides the Web server port for `pu serve` (default `8080`) |

## Logging

The console shows only `error` and `critical`; the file gets `PU_LOG_LEVEL` (default `info`) and goes to `<data-dir>/logs/pu.log`, rotating at 5MB and keeping 3 files.

The data directory is `$PU_HOME` when it is set, and otherwise the workspace's `.pu/`. It is the workspace this run is about, not the directory the shell happened to be in: `pu -C /tmp/proj` writes `/tmp/proj/.pu/logs/pu.log`. `pu setup` logs too, since the one thing worth reading afterwards is why a file was refused or where it was written.

The writer behind the file is an async logger on a single thread pool. That pool is created once per process and never replaced, so a second `Runtime` — a retried server, a second `pu serve` in the same process — builds a new logger on the pool the first one is still writing through. Rebuilding the pool instead would leave the earlier logger posting into a queue that no longer exists.

