# Web UI and API

`pu serve` starts a local web UI on top of the same single-session runtime. Open
`http://127.0.0.1:8080` in a browser and chat with the active agent:

```bash
./build/pu serve                       # listen on 127.0.0.1:8080
./build/pu serve --bind 0.0.0.0 --port 9000
```

A server serves the directory it was started in and stays there, so serving several
workspaces at once means one server per directory; the workspace can name its port
(`--bind`/`--port`, then `PU_SERVE_BIND`/`PU_SERVE_PORT`, then the file):

```json
"serve": { "bind": "127.0.0.1", "port": 8087 }
```

The page takes the workspace label from `/api/session`; it does not keep a separate
server list or read a local registry file.

> **Warning** — the server has no authentication and no origin checks, so
> anyone who can reach the port can read the session history and run the active
> agent's tools. Keep the default loopback bind unless the port is protected by
> other means. [security.md](../security.md) is where the rest of the trust boundary is
> stated.

Each message carries an **edit** link that steps back to before that turn; sending
the text again replaces it. See `/rewind` in the [commands.md](../commands.md).
The front-end is plain scripts with no build step, served from `web/` including its
subdirectories — [ui.md](ui.md) owns the modules and the load-order rule that keeps them
that way. Under the composer the page shows the
context the last reply ran against, from
the counts the provider returned, and how much of the model's window that is when the
endpoint states one. An endpoint that states none leaves the bar empty and the count alone,
because a guess would read like a fact; `context_window` in `agents.json` supplies a figure
the vendor does not.

## WebSocket

Chat is a WebSocket at `ws://<address>:<port>/ws`. Everything else is REST, for control
and status. The page names itself on the upgrade (`/ws?client=<tab-id>`), so a reload
and a reconnect are recognisably the same page.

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
{"type":"usage","payload":{"prompt_tokens":48213,"completion_tokens":312,"total_tokens":48525,"cached_tokens":41000,"duration_ms":1840,"rounds":2,"model":"gpt-4o-mini-2024-07-18","vendor":"openai","timing":{"duration_ms":1840,"round_ms":[820,1010],"tools":[{"id":"call_1","name":"execute_bash","duration_ms":24}]},"total":{"turns":7,"duration_ms":16120,"rounds":11,"prompt_tokens":290144,"completion_tokens":2210,"total_tokens":292354,"cached_tokens":241000,"priced_turns":0}}}
{"type":"busy","payload":{"text":"This session is already open in another page."}}
{"type":"done","payload":{"model":"gpt-4o-mini-2024-07-18"}}
{"type":"error","payload":{"text":"error description","status":502}}
```

`error` carries the coarse HTTP status the failure would answer with at a route -- the
same mapping `src/serve/error_status.cpp` makes -- and `500` when the failure carries no
code. A page that wants to tell an upstream refusal from this build's own fault reads the
number instead of the words.

`usage` carries what the turn that just ended cost; `prompt_tokens` is the context
that turn ran against, so it grows with the conversation and is what a page can show
against a model's window. It arrives before `done`, and a provider that reports no
counts sends none. `total_tokens` is the vendor's own total where it reported one, not
a number this build derives. `rounds` counts the provider calls the turn made, since one
reply that called three tools spent two rounds and the counts are both their sum. `cost`
appears only where the vendor priced the call, under the vendor's own unit. `duration_ms`
is the monotonic elapsed time of the turn, and `timing` carries the per-round and
per-tool splits the page does not need to store but can show while a turn is live.

The frame describes a turn with the same object `/api/history` replays beside the
finished message, so a page parses one shape whether a turn is live or reloaded. The
frame names the vendor and model the turn actually used, so a page can measure the
turn's prompt against that window even after the endpoint changes. Only `total`
appears on the frame and not on the replayed turn. `total` is the same object
`/api/session` answers as `usage_total`, sent with the turn because it is already
known, so a page that has just watched a turn does not have to ask again to draw it. The
turn's `timing` object is live-only: `duration_ms` is also on the recorded `usage`, and
`round_ms`/`tools` are execution metadata carried on the frame rather than stored with
the conversation.

A reply is a tree of blocks. `block_start` names a block and its kind; `block_delta`
appends text to the named block; `block_end` closes it. Reasoning is sent as one
block per reasoning block the provider emitted: the first delta of each provider
block opens a `reasoning` block and later deltas append to it, so consecutive
reasoning blocks stay separate and one long block is never split by tool calls or
text length. Tool calls are peers of reasoning and text, never their children:
the page draws them in the order the frames arrive. `tool_end` carries the call's
`name` and `args` as well, because a page that reconnected mid-command is replayed
the end without the start: what it draws has to come from the end itself. A `turn_snapshot`
carries the same tree under `blocks`, including `children` and `collapsed`, so
replay and live stream share one shape.

`tool_end` carries `page` when the result was a page, and omits it when it was not.
The field holds the paging envelope the tool result itself carried -- `lines`,
`stored`, `read_more`, `buffer` -- because a page of a 3500-line log and a whole
answer are the same string of text, and the envelope is the only thing that says
which is which. Absent means the whole output is in hand, which is what every
result said before the field existed, so a page that ignores it draws what it
drew before. `/api/history` replays the same field on a finished turn's `tool`
message, so a reloaded page draws its pages the way the live turn did.

A running command is stopped by `cancel`, which stops the turn it belongs to:
one button on the composer rather than one per command, since a command is never
the thing a reader wants to end on its own.

When the agent's policy names `approval_patterns`, a matching command sends
`approval_ask` before it runs and the turn thread parks until
`resolve_approval` answers. Allowed, the command runs; denied, the result is the
refusal with the note in `error`. `cancel` sets the cancel token and leaves the
connection open; the turn then ends with `done`. Reasoning is a `reasoning`
block, rendered as a collapsible container; an endpoint that reports no reasoning
sends none. `notice` is a reply that is known to be incomplete (token limit or
content filter) and is not an error. `done` names the model that answered, which
a vendor may have chosen.

A turn belongs to the client watching it. A `cancel` ends it with `done` and keeps what
already arrived. Closing the page or losing the connection ends it too, and what it had
written is not kept, so the session is left holding the question and no answer;
reconnecting then shows the conversation without the reply that was in progress.

A session has one page. While a page is attached, a second connection is answered with
`busy` and closed rather than taking over, since taking over would mean ending the
reply the page already there is reading. The comparison is the `client` name from the
upgrade: the same tab reconnecting takes the session back and the socket it left behind
is closed, while a different tab is refused. A client that names nothing is a page of
its own, so every connection from it is a second page.

## REST endpoints

Every answer is one object carrying `success`, with the payload under the key the route names:
`{"messages": [...], "success": true}` for a listing, and the handler's own members merged
in for everything else. The key is part of the route rather than something each handler
decides, so two listings cannot drift into two shapes.

**Who may read a route is a column of this table, not a comparison of paths in the
dispatcher.** A row that does not state its audience does not compile. `anyone` means the
bind address is the control, which is why the bind is the setting that matters;
`loopback` means the answer is a fact about this machine and the route refuses a caller
from anywhere else with `403`.

| Method | Path | Audience | Description |
| :----- | :--- | :------- | :---------- |
| `GET` | `/api/session` | anyone | Current session info (agent, vendor/model), `context_window` (the model's window, `0` when nobody states one), the settings in force, `usage_total`: what the conversation has spent, and `server`: the `name` and `port` this server answers by |
| `GET` | `/api/history` | anyone | `messages`: the full conversation (user, assistant and tool messages); a message that carries more than words has `attachments`, each `{"kind", "media_type", "name", "source"}` where `source` is the id to ask `/api/attachment` for. An assistant turn carries `output_blocks`: reasoning, text and tool calls in the order the provider emitted them. Every block carries a stable `id`. A reasoning block has `kind`, `text` and `signature` when the provider sent one; a text block has `kind` and `text`; a tool block has `kind`, `tool` and `status` (`pending`, `completed`, `interrupted`). Assistant turns carry no derived `content`, `reasoning`, `tool_calls` or `tool_call_status`; `output_blocks` is the one ordered representation. Every result carries the parsed `output`/`error` the stream showed |
| `GET` | `/api/attachment?id=<source>` | anyone | The bytes a message carries, as the `Content-Type` the block states — `application/octet-stream` when it states none. Not JSON: the page puts this address in an `img`. An id the store no longer holds is `404`, and the answer is `Cache-Control: private, max-age=31536000, immutable`, because a payload never changes once stored. It is routed ahead of the table because it answers a body rather than a `{key: value}` envelope |
| `POST` | `/api/attachment` | anyone | A file the page uploads before the message is sent, as the body itself with a `Content-Type` naming the type. The answer is `{"id", "media_type", "name"}`; the `run` frame carries only the `id`. No type is refused here: which kinds a turn can use is the vendor's answer (`/api/capabilities`), and a type refused at the upload that a vendor would have carried is a file uploaded for nothing. A type no vendor on this build carries is still stored, and the turn refuses it with a reason naming the vendors that would take it. A body over its medium's bound (`max_image_bytes` for `image/`, `max_audio_bytes` for `audio/` and `video/`, `max_payload_bytes` otherwise) is `413`, and the reason names the type and its number |
| `POST` | `/api/transcribe?language=<tag>` | anyone | A recording turned into words. The body is the audio itself — wav, mp3 or flac, with a matching `audio/*` `Content-Type`, since the container is guessed from the type — and anything else is `415`. Held to `paging.max_audio_bytes` — not the picture bound — since a recording and a screenshot differ by an order of magnitude; a larger one is `413` naming the bound for its type. `language` is optional and goes to the model as a hint. The answer is `{"text": "..."}`, trimmed, and empty when nothing was said. `501` means the endpoint in force does not transcribe at all — no vendor row for it states a route and it names none of its own — `502` that the far side answered the route with a refusal — a `llamacpp` model loaded without an audio projector is the common one. Where the endpoint names a `transcription_address`, the recording goes to *that* server, at *its* route: the vendor's row describes the chat product, and a separate transcription server's path (an OpenAI-compatible `/v1/audio/transcriptions`) is not on any chat row. Routed ahead of the table for the same reason `/api/attachment` is: the body is bytes, and a table handler is handed parsed JSON. The recording is not stored and not attached to the message; only the text is |
| `GET` | `/api/endpoint` | anyone | The endpoint in force: `vendor`, `model`, `address` and `protocol` — always a concrete route name — then the sampling settings `temperature`, `max_tokens`, `top_p`, `seed` and `context_window`, each `null` when nothing set it, and `thinking` — the level the model answers at, `"auto"` when it stated none. It answers about one endpoint and nothing else — what it could be instead is the vendor table (`/api/vendors`) and one vendor's catalogue (`/api/catalogue`) |
| `POST` | `/api/endpoint` | anyone | Choose an endpoint (`{"vendor":"openai","protocol":"chat-completions","model":"gpt-4.1","address":"https://example.test/v1"}`). It takes effect in this run and is written into the agent's `endpoint`, so the next run starts where this one left off. `address` is optional: omitted or empty means the route's own default, and a vendor change drops the old address because it names the other vendor's server. `protocol` is required: missing or empty is refused with `400`. The wizard fills it from the vendor default, and the page sends it with every save. The page always names the route it chose — omitting it would pin a reader to the route they are leaving. It is written as spelled, so a `$VAR` placeholder stays a placeholder and is never expanded into this run's resolved value. A value that names no destination — no `http://` or `https://`, or one containing spaces — is refused with `400` before anything is written. A `vendor` that is no vendor this build carries is refused with `400` too, and the reason names them all — `Unknown vendor: gpt; name one of ollama, ollama-cloud, openai, deepseek, nvidia, tencent, llamacpp, anthropic` — because the page lets a vendor be typed into a box rather than only picked from a menu, so this refusal is the only place a reader is told what the list held. The sampling settings ride alongside: `temperature`, `max_tokens`, `top_p`, `seed`, `context_window`, each optional, where absent leaves what is in force and an explicit `null` clears it. They are read one by one rather than taken whole, so a page cannot write a field this endpoint does not own. Out-of-range values are refused with `400`: `temperature` outside 0–2, `max_tokens` not positive, `top_p` outside (0, 1]. `thinking` goes with them, as one of `auto`, `none`, `low`, `medium` or `high`: `auto` and `null` both mean “no level of our own” and are written into the file as `default`, the word the loader reads back as that same absence, while any other string is refused with `400`. `transcription_address` rides alongside and is optional: a destination naming a server that hears, where the chat product does not. Naming one writes `/v1/audio/transcriptions` into `transcription_path` beside it — the route belongs to that server, not to the chat row — and an empty string or `null` erases both, restoring "transcribe where the turns go, if that product can". It is checked by the same `address` rule, so a value that is not a destination is `400`. The path, model and key of a dictation server are the file's to state rather than this endpoint's, since a key is not a form's to set |
| `GET` | `/api/vendors` | anyone | Every vendor this build carries, in the order of the table: `{"vendors": ["ollama", ...], "default_protocols": {"ollama": "ollama-native", ...}, "routes": {"openai": [{"protocol": "chat-completions", "address": "https://api.openai.com/v1"}, {"protocol": "responses", "address": "https://api.openai.com/v1"}], ...}}`. `routes` answers the vendor names with the routes each product declares, in table order. A route carries its protocol, the default address that belongs to it, and the protocol capabilities that decide which features make sense, so a page can offer the protocol question, fill the address box from the same fact, and describe what the route can carry. The list and the map are the build's own, not asked of any address, so they answer even when no vendor is reachable |
| `GET` | `/api/capabilities` | anyone | What the vendor in force will carry: `vendor`, `attachments` (the wire's name — `openai_blocks`, `anthropic_blocks`, `ollama_images` or `none`), `kinds` (`image`, `text`, and `file` only for a protocol with a document block), and `accept`, the picker filter those kinds spell out. Read from the vendor's table row, so a page asks the vendor what it carries rather than inferring it from the protocol format; `file` off this list means the turn would refuse one, and the picker should not offer it |
| `GET` | `/api/catalogue?vendor=<name>&protocol=<name>` | anyone | What one vendor says it serves: `vendor`, `models` (the names it lists), and `error` when it could not be asked — no key in the environment, address down. The key is the one a turn would read from the environment, so none crosses the protocol. `protocol` is required and names which of the product's routes to ask; a missing or unknown name is `400`, and one the product cannot list is `error` naming it rather than an empty list that reads as a product serving nothing. It is asked at the address the agent file gives when that vendor is the one in force, and at the route's own default otherwise: asking the default for a vendor that was pointed somewhere else would list nothing, after a connect timeout, for a vendor that answers perfectly well. The page asks when a form is opened, so the answer is that vendor's catalogue rather than the current endpoint's |
| `POST` | `/api/rewind` | anyone | Step back to before a turn (`{"turn":n}`); the next message replaces it |
| `GET` | `/api/settings` | anyone | Every setting this build knows, with the value in force and whether it came from this session or the agent |
| `POST` | `/api/settings` | anyone | Set one (`{"name":"thinking","value":"high"}`); a missing or `null` `value` clears it |
| `POST` | `/api/settings/reset` | anyone | Drop every override and go back to the agent's configuration |
A request that fails is answered with the status that names whose it is: `400` for one the
caller can fix — a body that is not JSON, a value that is missing or unknown, a state that
cannot serve it, such as a step back while a tool call is pending — `404` where a name or a
route does not exist, `403` for a route whose audience excludes the caller's address, and
`500` where the operation failed. A refusal carries `success: false` and the reason in
`error`.

`403` is the only audience refusal, and it says one thing: the route was answered by
reaching this machine and this caller did not.
