# Web UI and API

`pu serve` starts a local web UI on top of the same single-session runtime. Open `http://127.0.0.1:8080` in a browser and chat with the active agent:

```bash
./build/pu serve                       # listen on 127.0.0.1:8080
./build/pu serve --bind 0.0.0.0 --port 9000
```

A server serves the directory it was started in and stays there, so serving several workspaces at once means one server per directory; the workspace can name its port (`--bind`/`--port`, then `PU_SERVE_BIND`/`PU_SERVE_PORT`, then the file):

```json
"serve": { "bind": "127.0.0.1", "port": 8087 }
```

The page takes the workspace label from `/api/session`; it does not keep a separate server list or read a local registry file.

> **Warning** — the server has no authentication and no origin checks, so
> anyone who can reach the port can read the session history and run the active
> agent's tools. Keep the default loopback bind unless the port is protected by
> other means. [security.md](../security.md) is where the rest of the trust boundary is
> stated.

Each message carries an **edit** link that steps back to before that turn; sending the text again replaces it. See `/rewind` in the [commands.md](../commands.md). The front-end is plain scripts with no build step, served from the page directory resolved by `GetWebDir` including its subdirectories — [ui.md](ui.md) owns the modules, the load-order rule that keeps them that way, and the directory lookup. Under the composer the page shows the context the last reply ran against, from the counts the provider returned, and how much of the model's window that is when the model binding states one. An endpoint that states none leaves the bar empty and the count alone, because a guess would read like a fact; `context_window` in `agents.json` supplies a figure the product does not.

## WebSocket

Chat is a WebSocket at `ws://<address>:<port>/ws`. Everything else is REST, for control and status. The page names itself on the upgrade (`/ws?client=<tab-id>`), so a reload and a reconnect are recognisably the same page.

**Client → server**

```json
{"type":"run","payload":{"text":"user message"}}
{"type":"cancel"}
{"type":"resolve_approval","payload":{"allow":true,"text":"optional note"}}
```

**Server → client**

```json
{"type":"block_start","payload":{"id":"b1","kind":"text"}}
{"type":"block_delta","payload":{"id":"b1","text":"token part"}}
{"type":"block_end","payload":{"id":"b1"}}
{"type":"block_start","payload":{"id":"r1","kind":"reasoning"}}
{"type":"block_delta","payload":{"id":"r1","text":"reasoning part"}}
{"type":"block_end","payload":{"id":"r1"}}
{"type":"tool_start","payload":{"id":"call_1","name":"execute_bash","args":{"command":"ls"}}}
{"type":"tool_end","payload":{"id":"call_1","name":"execute_bash","args":{"command":"ls"},"output":"...","error":"","duration_ms":24,"page":{"lines":{"first":1,"last":80,"of":3500},"stored":{"printed":3500,"kept":2048,"dropped":1452,"printed_bytes":200000,"kept_bytes":120000,"kept_from":"the end"},"read_more":{"how":"call execute_bash again with at=<line number>, or with query=<text> to find the lines containing it","covered":{"first":0,"last":2048}},"buffer":{"id":"b1","source":"ls","rank":0}}}}
{"type":"notice","payload":{"text":"the reply stopped at the token limit..."}}
{"type":"usage","payload":{"prompt_tokens":48213,"completion_tokens":312,"total_tokens":48525,"cached_tokens":41000,"duration_ms":1840,"rounds":2,"timestamp":"2026-12-13T06:00:00Z","model":"gpt-4o-mini-2024-07-18","product":"openai","timing":{"duration_ms":1840,"round_ms":[820,1010],"tools":[{"id":"call_1","name":"execute_bash","duration_ms":24}]},"total":{"turns":7,"duration_ms":16120,"rounds":11,"prompt_tokens":290144,"completion_tokens":2210,"total_tokens":292354,"cached_tokens":241000,"priced_turns":0}}}
{"type":"busy","payload":{"text":"This session is already open in another page."}}
{"type":"done","payload":{"model":"gpt-4o-mini-2024-07-18"}}
{"type":"error","payload":{"text":"error description","status":502}}
```

`error` carries the coarse HTTP status the failure would answer with at a route -- the same mapping `src/serve/error.cpp` makes -- and `500` when the failure carries no code. A page that wants to tell an upstream refusal from this build's own fault reads the number instead of the words.

`usage` carries what the turn that just ended cost, with the `timestamp` its assistant node was stamped with, so a live reply and a replayed one draw the same time beside the figures. `prompt_tokens` is the context that turn ran against, so it grows with the conversation and is what a page can show against a model's window. It arrives before `done`, and a provider that reports no counts sends none. `total_tokens` is the product's own total where it reported one, not a number this build derives. `rounds` counts the provider calls the turn made, since one reply that called three tools spent two rounds and the counts are both their sum. `cost` appears only where the product priced the call, under the product's own unit. `duration_ms` is the monotonic elapsed time of the turn, and `timing` carries the per-round and per-tool splits the page does not need to store but can show while a turn is live.

The frame describes a turn with the same object `/api/history` replays beside the finished message, so a page parses one shape whether a turn is live or reloaded. The frame names the product and model the turn actually used, so a page can measure the turn's prompt against that window even after the model binding changes. Only `total` appears on the frame and not on the replayed turn. `total` is the same object `/api/session` answers as `usage_total`, sent with the turn because it is already known, so a page that has just watched a turn does not have to ask again to draw it. The turn's `timing` object is live-only: `duration_ms` is also on the recorded `usage`, and `round_ms`/`tools` are execution metadata carried on the frame rather than stored with the conversation.

A reply is a tree of blocks. `block_start` names a block and its kind; `block_delta` appends text to the named block; `block_end` closes it. Reasoning is sent as one block per reasoning block the provider emitted: the first delta of each provider block opens a `reasoning` block and later deltas append to it, so consecutive reasoning blocks stay separate and one long block is never split by tool calls or text length. Tool calls are peers of reasoning and text, never their children: the page draws them in the order the frames arrive. `tool_end` carries the call's `name` and `args` as well, because a page that reconnected mid-command is replayed the end without the start: what it draws has to come from the end itself. A `turn_snapshot` carries the same tree under `blocks`, including `children` and `collapsed`, so replay and live stream share one shape.

`tool_end` carries `page` when the result was a page, and omits it when it was not. The field holds the paging envelope the tool result itself carried -- `lines`, `stored`, `read_more`, `buffer` -- because a page of a 3500-line log and a whole answer are the same string of text, and the envelope is the only thing that says which is which. Absent means the whole output is in hand, which is what every result said before the field existed, so a page that ignores it draws what it drew before. `tool_end` carries `agent` when the tool was a delegated ask: the child workspace's own name and model -- who actually answered -- which the card shows beside the output. `/api/history` replays the same field on a finished turn's `tool` message, so a reloaded page draws its pages the way the live turn did.

A running command is stopped by `cancel`, which stops the turn it belongs to: one button on the composer rather than one per command, since a command is never the thing a reader wants to end on its own.

When the agent's policy names `approval_patterns`, a matching command sends `approval_ask` before it runs and the turn thread parks until `resolve_approval` answers. Allowed, the command runs; denied, the result is the refusal with the note in `error`. `cancel` sets the cancel token and leaves the connection open; the turn then ends with `done`. Reasoning is a `reasoning` block, rendered as a collapsible container; a model binding that reports no reasoning sends none. `notice` is a reply that is known to be incomplete (token limit or content filter) and is not an error. `done` names the model that answered, which a product may have chosen.

A turn belongs to the client watching it. A `cancel` ends it with `done` and keeps what already arrived. Closing the page or losing the connection ends it too, and what it had written is not kept, so the session is left holding the question and no answer; reconnecting then shows the conversation without the reply that was in progress.

A session has one page. While a page is attached, a second connection is answered with `busy` and closed rather than taking over, since taking over would mean ending the reply the page already there is reading. The comparison is the `client` name from the upgrade: the same tab reconnecting takes the session back and the socket it left behind is closed, while a different tab is refused. A client that names nothing is a page of its own, so every connection from it is a second page.

## REST endpoints

### Model binding

`GET /api/model-binding` always returns a concrete `protocol`. `POST /api/model-binding` requires `product`, `protocol` and `model`; the server never inherits or infers one. `GET /api/catalogue?product=<name>&protocol=<name>` requires both names and echoes the protocol it answered; catalogue caches are keyed by product and protocol. `GET /api/products` carries `default_protocols` beside `products` and `routes`, so the UI reads a map instead of treating route order as a contract. Web drafts carry a protocol even when the protocol field is hidden.

Every answer is one object carrying `success`, with the payload under the key the route names: `{"messages": [...], "success": true}` for a listing, and the handler's own members merged in for everything else. The key is part of the route rather than something each handler decides, so two listings cannot drift into two shapes.

**Who may read a route is a column of this table, not a comparison of paths in the dispatcher.** A row that does not state its audience does not compile. `anyone` means the bind address is the control, which is why the bind is the setting that matters; `loopback` means the answer is a fact about this machine and the route refuses a caller from anywhere else with `403`.

| Method | Path | Audience | Description |
| :----- | :--- | :------- | :---------- |
| `GET` | `/api/session` | anyone | Current session info (agent, product/model), `context_window` (the model's window, `0` when nobody states one), the settings in force, `usage_total`: what the conversation has spent, and `server`: the `name` and `port` this server answers by |
| `GET` | `/api/history` | anyone | `messages`: the full conversation (user, assistant and tool messages); a message that carries more than words has `attachments`, each `{"kind", "media_type", "name", "source"}` where `source` is the id to ask `/api/attachment` for. An assistant turn carries `output_blocks`: reasoning, text and tool calls in the order the provider emitted them. Every block carries a stable `id`. A reasoning block has `kind`, `text` and `signature` when the provider sent one; a text block has `kind` and `text`; a tool block has `kind`, `tool` and `status` (`pending`, `completed`, `interrupted`). Assistant turns carry no derived `content`, `reasoning`, `tool_calls` or `tool_call_status`; `output_blocks` is the one ordered representation. Every result carries the parsed `output`/`error` the stream showed |
| `GET` | `/api/attachment?id=<source>` | anyone | The bytes a message carries, as the `Content-Type` the block states — `application/octet-stream` when it states none. Not JSON: the page puts this address in an `img`. An id the store no longer holds is `404`, and the answer is `Cache-Control: private, max-age=31536000, immutable`, because a payload never changes once stored. It is routed ahead of the table because it answers a body rather than a `{key: value}` envelope |
| `POST` | `/api/attachment` | anyone | A file the page uploads before the message is sent, as the body itself with a `Content-Type` naming the type. The answer is `{"id", "media_type", "name"}`; the `run` frame carries only the `id`. Upload does not decide whether the route can carry the type: the turn refuses an attachment the selected protocol cannot carry. A body over its medium's bound (`max_image_bytes` for `image/`, `max_audio_bytes` for `audio/` and `video/`, `max_payload_bytes` otherwise) is `413`, and the reason names the type and its number |
| `POST` | `/api/transcribe?language=<tag>` | anyone | A recording turned into words. The body is the audio itself — wav, mp3 or flac, with a matching `audio/*` `Content-Type`, since the container is guessed from the type — and anything else is `415`. Held to `paging.max_audio_bytes` — not the picture bound — since a recording and a screenshot differ by an order of magnitude; a larger one is `413` naming the bound for its type. `language` is optional and goes to the model as a hint. The answer is `{"text": "..."}`, trimmed, and empty when nothing was said. `501` means the model binding in force does not transcribe at all — no product row for it states a route and it names none of its own — `502` that the far side answered the route with a refusal — a `llamacpp` model loaded without an audio projector is the common one. Where the model binding names a `transcription_address`, the recording goes to *that* server, at *its* route: the product's row describes the chat product, and a separate transcription server's path (an OpenAI-compatible `/v1/audio/transcriptions`) is not on any chat row. Routed ahead of the table for the same reason `/api/attachment` is: the body is bytes, and a table handler is handed parsed JSON. The recording is not stored and not attached to the message; only the text is |
| `GET` | `/api/model-binding` | anyone | The model binding in force: `product`, `model`, `address` and `protocol` — always a concrete route name — then the sampling settings `temperature`, `max_tokens`, `top_p`, `frequency_penalty`, `presence_penalty` (the penalties are `chat-completions` only), `seed` and `context_window`, each `null` when nothing set it. `reasoning_effort` is the canonical effort or `"auto"`; `reasoning_budget` is the positive token budget or `null`. It answers about one model binding and nothing else — what it could be instead is the product table (`/api/products`) and one product's catalogue (`/api/catalogue`) |
| `POST` | `/api/model-binding` | anyone | Choose a model binding (`{"product":"openai","protocol":"chat-completions","model":"gpt-4.1","address":"https://example.test/v1"}`). It takes effect in this run and is written into the agent's `model_binding`, so the next run starts where this one left off. `address` is optional: omitted or empty means the route's own default, and a product change drops the old address because it names the other product's server. `protocol` is required and must name a route the product declares. The sampling settings ride alongside: `temperature`, `max_tokens`, `top_p`, `frequency_penalty`, `presence_penalty` (the penalties are `chat-completions` only), `seed` and `context_window`, each optional, where absent leaves what is in force and an explicit `null` clears it. Out-of-range values are refused with `400`. `reasoning_effort` accepts the canonical values `off`, `minimal`, `low`, `medium`, `high`, `xhigh`, `max` and `ultra`; `auto` and `null` mean no control of its own and omit the key from the file. `max` and `ultra` are distinct and are never converted into one another. `reasoning_budget` accepts a positive whole number on a budget route. A reasoning key that belongs to another route is refused. `transcription_address` rides alongside and is optional: a destination naming a server that hears, where the chat product does not. Naming one writes `/v1/audio/transcriptions` into `transcription_path` beside it; an empty string or `null` erases both |
| `GET` | `/api/products` | anyone | Every product this build carries, in table order: `{"products": [...], "default_protocols": {...}, "routes": {...}}`. Each route carries its `protocol`, default `address`, canonical fallback `efforts`, `reasoning_control` (`effort`, `budget` or `none`) and protocol capabilities. The canonical efforts are the route vocabulary used when a model publishes none; they are not native upstream words. The list and map are the build's own, so they answer even when no product is reachable |
| `GET` | `/api/capabilities` | anyone | What the protocol in force will carry: `product`, `attachments` (the protocol name), `kinds` (`image`, `text`, and `file` only for a protocol with a document block), and `accept`, the picker filter those kinds spell out. `file` off this list means the turn refuses one rather than dropping it |
| `GET` | `/api/catalogue?product=<name>&protocol=<name>` | anyone | What one product says it serves: `product`, `models` (each with `id`, optional `label` and `summary`, and normalized `capabilities` including `tools`, `images`, `structured_output`, `thinking`, `efforts`, `default_effort`, `can_disable_reasoning`, `only_reasoning`, `modalities`, `max_input_tokens` and `supported_endpoints`), and `error` when it could not be asked. The efforts are canonical values, not native product words. `protocol` is required and names which of the product's routes to ask; a missing or unknown name is `400`, and one the product cannot list is `error` naming it rather than an empty list |
| `POST` | `/api/rewind` | anyone | Step back to before a turn (`{"turn":n}`); the next message replaces it |
| `GET` | `/api/settings` | anyone | Every setting this build knows, with the value in force and whether it came from this session or the agent |
| `POST` | `/api/settings` | anyone | Set one (`{"name":"reasoning_effort","value":"high"}`); a missing or `null` `value` clears it. The setting names are the same canonical controls used by the model binding |
| `POST` | `/api/settings/reset` | anyone | Drop every override and go back to the agent's configuration |
A request that fails is answered with the status that names whose it is: `400` for one the caller can fix — a body that is not JSON, a value that is missing or unknown, a state that cannot serve it, such as a step back while a tool call is pending — `404` where a name or a route does not exist, `403` for a route whose audience excludes the caller's address, and `500` where the operation failed. A refusal carries `success: false` and the reason in `error`.

`403` is the only audience refusal, and it says one thing: the route was answered by reaching this machine and this caller did not.
