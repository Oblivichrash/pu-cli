# The Web API

Everything the page gets from `pu serve`, over the WebSocket and over REST. The page that consumes it is described in [ui.md](ui.md).

## WebSocket

The socket connects at `/ws` with an optional `?client=<tab name>`.

A frame of type `run` is queued to the single `SessionRunner` worker; the `OutputCallback` comes back as

| Type | Carries | Note |
| :--- | :------ | :--- |
| `block_start` | `id`, `kind` | `text`, `reasoning` or `tool` |
| `block_delta` | `id`, `text` | Append only; the client never rewrites the block |
| `block_end` | `id` | |
| `tool_end` | `name`, `args`, paging envelope | Peers of reasoning and text, in arrival order |
| `turn_snapshot` | the whole block tree | Sent once on connect or reconnect |
| `notice` | `text` | A known-incomplete reply: token limit or content filter |
| `done` | `model` | Ends every run, cancelled or not |
| `usage` | the turn's ledger row: `request_tokens`, `prompt_tokens`, `completion_tokens`, `total_tokens`, `cached_tokens`, `cost`, `rounds`, `duration_ms`, plus `total` (the session total) | `request_tokens` is what the last request sent and the figure the context measure reads |
| `approval_ask` | `question` | Parks the turn thread |
| `error` | `error` | |

`block_start`/`block_delta`/`block_end` build a tree; reasoning is one `reasoning` block per provider reasoning block, and tool calls are peers of reasoning and text in arrival order. `tool_end` repeats `name` and `args` so a mid-command reconnect can draw it without the start, and carries the paging envelope (`lines`, `stored`, `read_more`, `buffer`) only when the result was a page, plus `agent` for a delegated ask. `turn_snapshot` and `/api/history` replay the same tree under `blocks` (with `children` and `collapsed`), and `/api/history` replays `page` and `agent` on finished tool messages.

`cancel` stops the turn and its running command, ends with `done`, and keeps what already arrived; closing the page or losing the connection ends the turn without keeping the partial reply. `approval_ask` parks the turn thread until `resolve_approval` answers (allowed runs the command, denied records the refusal with the note in `error`), bounded by `kApprovalTimeout`.

One client owns a session: a second connection gets `busy` and is closed. The `client` name from the upgrade identifies the tab — the same tab reconnecting takes back the session and closes its old socket, while a different or unnamed tab is refused.

## REST endpoints

Every answer is one object carrying `success`, with the payload under the key the route names: `{"messages": [...], "success": true}` for a listing, and the handler's own members merged in for everything else. The key is part of the route rather than something each handler decides, so two listings cannot drift into two shapes.

**Who may read a route is a column of this table, not a comparison of paths in the dispatcher.** A row that does not state its audience does not compile. `anyone` means the bind address is the control, which is why the bind is the setting that matters; `loopback` means the answer is a fact about this machine and the route refuses a caller from anywhere else with `403`.

An assistant turn carries no derived `content`, `reasoning`, `tool_calls` or `tool_call_status`: `output_blocks` is the one ordered representation, every block carrying a stable `id`, and a tool block its `kind`, `tool` and `status`. So a block list can be ordered by id and a reconnect finds the block it left.

| Method | Path | Audience | Description |
| :----- | :--- | :------- | :---------- |
| `GET` | `/api/session` | anyone | The session in force: agent, product/model, `context_window`, the settings in force, `usage_total` (what the conversation has spent), `server` (`name`, `port`) and `tools` (one `name` plus one `description` each) |
| `GET` | `/api/history` | anyone | `messages`: the full conversation. A message carrying more than words has `attachments`, each `{"kind", "media_type", "name", "source"}` where `source` is the id to ask `/api/attachment` for. Each result carries the parsed `output`/`error` the stream showed |
| `GET` | `/api/attachment?id=<source>` | anyone | The bytes a message carries, as the `Content-Type` the block states, `application/octet-stream` when it states none. Not JSON: the page puts this address in an `img`. An id the store no longer holds is `404`. Routed ahead of the table because it answers a body rather than a `{key: value}` envelope |
| `POST` | `/api/attachment` | anyone | A file the page uploads before the message is sent: the body itself, with a `Content-Type` naming the type. Answers `{"id", "media_type", "name"}`; the `run` frame carries only the `id`. Upload does not decide whether the route can carry the type — the turn refuses an attachment the selected protocol cannot |
| `POST` | `/api/transcribe?language=<tag>` | anyone | A recording turned into words. The body is the audio itself — wav, mp3 or flac with a matching `audio/*` `Content-Type`, since the container is guessed from the type — and anything else is `415`; the page records 16 kHz mono PCM and wraps it in WAV so the endpoint gets a decodable container. `language` is optional and goes to the model as a hint. Answers `{"text": "..."}`, trimmed, empty when nothing was said. `501` means no transcription route is configured; `502` that the far side refused. Where the `transcription` section names an `address`, the recording goes to *that* server at *its* `path` with its optional `model` and Bearer `api_key` — the product row describes the chat product, and a separate transcription server's path is not on any chat row. Routed ahead of the table for the same reason `/api/attachment` is. The recording is not stored and not attached to the message; only the text is |
| `GET` | `/api/model-binding` | anyone | The model binding in force: `product`, `model`, `address` and `protocol` — always a concrete route name — then the sampling settings, each `null` when nothing set it. `reasoning_effort` is the canonical effort or `"auto"`; `reasoning_budget` the positive token budget or `null`. It answers about one model binding and nothing else: what it could be instead is `/api/products`, `/api/catalogue` or `/api/transcription` |
| `POST` | `/api/model-binding` | anyone | Choose a model binding (`{"product", "protocol", "model", "address"}`). Takes effect in this run and is written into the agent's `model_binding`, so the next run starts where this one left off. `address` is required in `agents.json` and refused at load when omitted, so a binding never dials an address its author did not choose; on this route an empty address keeps the one in force, and a product change drops the old address. `protocol` is required and must name a route the product declares. The sampling settings ride alongside, each optional: absent leaves what is in force, an explicit `null` clears it except `context_window`, which is required in `agents.json` and keeps its value. Out-of-range values are refused with `400`. A reasoning key belonging to another route is refused; `auto` and `null` omit the key from the file |
| `GET` | `/api/products` | anyone | Every product this build carries, in table order: `products`, `default_protocols` and `routes`. Each route carries its `protocol`, default `address`, canonical fallback `efforts`, `reasoning_control` (`effort`, `budget` or `none`) and protocol capabilities. The list and map are the build's own, so they answer even when no product is reachable |
| `GET` | `/api/capabilities` | anyone | What the protocol in force will carry: `product`, `attachments` (the protocol name), `kinds` (`image`, `text`, and `file` only for a protocol with a document block), and `accept`, the picker filter those kinds spell out. `file` off this list means the turn refuses one rather than dropping it |
| `GET` | `/api/catalogue?product=<name>&protocol=<name>` | anyone | What one product says it serves: `product`, `models` (each with `id`, optional `label` and `summary`, and normalized `capabilities`), and `error` when it could not be asked. `protocol` is required and names which of the product's routes to ask; a missing or unknown name is `400`, and one the product cannot list is `error` naming it rather than an empty list. Both arguments are required because the catalogue cache is keyed by product and protocol |
| `POST` | `/api/rewind` | anyone | Step back to before a turn (`{"turn": n}`); the next message replaces it |
| `GET` | `/api/settings` | anyone | Every setting this build knows, with the value in force and whether it came from this session or the agent |
| `POST` | `/api/settings` | anyone | Set one (`{"name", "value"}`); a missing or `null` `value` clears it. The setting names are the same canonical controls used by the model binding |
| `POST` | `/api/settings/reset` | anyone | Drop every override and go back to the agent's configuration |
| `GET` | `/api/transcription` | anyone | The shared voice input config: `address`, `path`, `model` (`null` when unset) and `available`, which says whether the current model binding plus this config reaches a dictation route. An empty `address` means the chat address; an empty `path` falls back to the product row's route only when no dedicated address is named |
| `POST` | `/api/transcription` | anyone | Update that config, written into the agent's top-level `transcription` object and untouched by model binding changes. Omitted fields keep what `agents.json` spells, including `${ENV_VAR}` placeholders; `api_key` is left untouched; an empty string or `null` clears a field, and clearing all fields removes the object. An `address` must be `http://`/`https://` (or `${ENV_VAR}`) and a `path` must start with `/`; neither may contain spaces. `api_key` is not handled by this route: set it in `agents.json` as `${ENV_VAR}` |

A request that fails is answered with the status that names whose it is: `400` for one the caller can fix — a body that is not JSON, a value that is missing or unknown, a state that cannot serve it, such as a step back while a tool call is pending — `404` where a name or a route does not exist, `403` for a route whose audience excludes the caller's address, and `500` where the operation failed. A refusal carries `success: false` and the reason in `error`. `403` is the only audience refusal, and it says one thing: the route was answered by reaching this machine and this caller did not.
