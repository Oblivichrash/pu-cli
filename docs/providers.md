# Provider differences

What each endpoint puts on the wire, and what it does with what comes back. This is reference material: which layer decides the provider is in [layout.md](layout.md).

## Which provider a request reaches

A vendor answers for an endpoint type. `src/vendors/` holds the vendor descriptors, and a descriptor states that product's name, default address, provider and catalogue read; `CreateProvider` and `ListModels` (`model/model_binding.hpp`) only look the type up in that table, so neither spells a vendor's endpoint or provider itself. Adding a vendor is a row, and removing one is the reverse. `Vendors()` is the list a build carries, so it is the answer to "which vendors does this build know" rather than any sentence here.

The OpenAI protocol itself is a layer below the vendor: `src/llm/openai_protocol.cpp` holds the endpoint, the request body, the SSE parse and the provider built on it; the address and headers are supplied by `FillProtocolConfig` and `RequestStyleFor`. So the `openai` and `tencent` vendors build the same protocol, and an agent of the `openai` vendor changes only the address, the headers and the response shape.

The vendors a build knows are the rows `Vendors()` returns, and the refusal lists them, so a misspelt name answers with the set rather than a pointer to this page. An entry that names none of them is refused at load time, as is one that names no vendor at all. "OpenAI compatible" covers OpenAI, DeepSeek thinking mode, vLLM and compatible vendors, all of which are the one `openai` vendor with a different `address`. A self-hosted OpenAI-compatible service is the same case: its base URL is an `openai` binding with a different address, and its `/v1/models` is the catalogue that answers which model names can be written there.

`llamacpp` is a row of its own rather than an `openai` entry pointed at a local port. It speaks the same protocol, so it is one helper call in its descriptor; the separate name exists because the answer to "which product answered this" is `llamacpp`, and a call priced as an OpenAI one would be a wrong answer rather than a default. The Anthropic-shaped route the same server also answers is not used: it would demand a version header and a `max_tokens` a local model has no use for.

A key is optional where a reader runs the server, not absent. Every row names a variable, so the key a turn sends comes from the same place whatever the product; what differs is `key_required`, which is what `setup` and `check` read. It is false for `llamacpp`, whose `--api-key` flag most copies are started without (`LLAMA_API_KEY`), and for `ollama`, which a proxy that authenticates may sit in front of (`OLLAMA_API_KEY`). Both read the variable and neither demands one: an unset variable leaves the turn keyless, which is what such a server wants, and a server started with a key answers `401` without it.

It is also the one row that transcribes. `POST {address}/audio/transcriptions` takes a multipart upload and answers the words in it, converting the upload to an `input_audio` chat turn on the way — so dictation and a picture in a prompt reach the model by the same route. The row carries the path and `VendorTranscriptionPath` reads it, which is how a caller asks whether a product transcribes instead of asking whether it is `llamacpp`. Two things the route does not promise: it exists only while a model with an audio projector (`-mmproj`) is loaded, and the format it reads is `miniaudio`'s — wav, mp3 or flac. A model loaded without one answers `501`, which is the whole of the "no audio model here" case and the reason the page drops its microphone button rather than retrying. Note that `serve` and this default address both want port 8080, so a `llamacpp` endpoint beside a running server needs one of the two moved.

A vendor is spelled in one place for the same reason as before — a stored session, an `agents.json` entry and an `/api/session` answer all name it, and answering "is it OpenAI?" separately at each site is what turns a third vendor into a lie rather than a failure. Whether a vendor carries a thinking level follows from the vendor, and no provider subclass overrides it.

`tencent` is one of these, not a third protocol: the same stream at a different base URL plus a header set. Its chat payload is normalized to the subset the upstream reads; the shared rules live in `src/llm/payload_normalization.cpp`, while the route's model-aware reasoning rewrite lives in `src/vendors/tencent/reasoning.cpp`. What this build sends to it lives in `src/vendors/tencent/descriptor.cpp`.

`anthropic` **is** a third protocol. Its content is a list of blocks rather than a string, its reply is dispatched on the SSE `event:` name that OpenAI never sets, and its system prompt is a top-level field rather than a message — folded out of the system message the turn built, not read from a second copy on the provider's config, since a second copy is a thing a caller can leave empty while the request looks correct. Sharing the OpenAI parser with a name table would have been a diff of every branch, so `AnthropicProvider` is a subclass of its own and the one place in this tree where the block representation and the string representation meet. The session stores a message as a block list, so what this provider builds on the way out is that list translated into Anthropic's block names and folded back in on the way home.

A product answers one or more **protocols**. `openai` and `nvidia` each carry a `chat-completions` and a `responses` route. `tencent` carries one `chat-completions` route at `https://www.workbuddy.cn/v2`, with the catalogue at `/v3/config`. The full upstream contract is in [tencent-workbuddy-upstream.md](design/tencent-workbuddy-upstream.md). The hosted NVIDIA route and the separate candidate NIM deployment services are described in [nvidia-nim-upstream.md](design/nvidia-nim-upstream.md).

`openai` answers two as well: `chat` at `/chat/completions`, and `responses` at `/responses`. The Responses protocol is a route rather than a product of its own because the account, the key and the catalogue are the same: a turn is a list of *items* rather than of messages, the system prompt is `instructions` rather than a leading message, a tool is declared flat with no `function` wrapper, and the reply is a stream of events whose `type` names each one. It carries a picture as an `input_image` item and no file at all, so its `attachments` is `kChatCompletionsBlocks`.

### Adding a protocol

Each protocol is one file under `src/llm/protocols/`, holding everything that protocol brings: how its reply is read, what a one-turn probe posts to it, the factories that build a turn and a listing, and the headers a listing carries. A fifth protocol is five edits:

1. `Protocol` one value in `include/pu/model/vendor.hpp`, before `kCount`. That member is the count, so a value appended after it is not counted and `ProtocolSpecs()` is not checked against it.
2. `src/llm/protocols/xxx_protocol.cpp`, exporting `XxxSpec()` with a `ReplyShape` (which members of a frame carry the reply and the counts), the probe body and the factories. Copy the smallest existing one — `src/llm/protocols/ollama_native.cpp` — and change what the protocol actually differs in.
3. `XxxSpec()` in the `kProtocolSpecRows` array in `src/llm/protocols/protocol_spec.cpp`, in enum order. The array's size is asserted against `kProtocolCount`, so a value without a row fails the build rather than reading every reply as empty.
4. `XxxProvider : StreamingProvider` in `src/llm/` if the protocol needs its own parser, as `openai_protocol.cpp` and the other three do, overriding the eight virtuals that `include/pu/llm/streaming_provider.hpp` declares.
5. A `RouteSpec` in the product descriptor under `src/vendors/`, naming its `default_address` and the catalogue it answers with; a row that takes everything the protocol brings is one `ListedRoute` call. The path, the provider and the probe body are the protocol's and are read from it, so a row cannot answer with another protocol's. A product's array lists every route it answers, and its first element is the default the wizard writes into `protocol`; runtime endpoints always name one.

A product is a row, a route is an array element: `openai` and `nvidia` are products whose two routes are their `chat` and `responses` protocols. Adding a route to a product never adds a name a reader has to learn.

**Onboarding a vendor is a row, and the default schema reads it.** A vendor that speaks the OpenAI-compatible catalogue needs one `ListedRoute` and one vendor row — the default schema reads `/models`, the `data` array, the `id` key and the capability fields, and fills the menu line and the hover from the names every such catalogue spells the same way. A vendor that names those fields differently declares its own in its shape (`name_key`, `description_keys`), the way Tencent's row declares a catalogue of its own; and a candidate schema can be asked against a live catalogue with `ListModels(endpoint, http, shape)` before the row is written. What a schema does not read is not lost: the vendor's own object rides beside the projection, and `pu models --detail unread` names the fields the shape has not met.

The capabilities each protocol declares, including whether it can continue on server-side state, are in [responses-remote-state.md](design/responses-remote-state.md). Which thinking words each vendor accepts, and what was measured to learn it, is in [reasoning-effort.md](design/reasoning-effort.md).

A row is not a fence. Naming a protocol a product's array does not mention still works: the route is assembled from the protocol table's own path and attachment facts, and cached, so `ollama` answers `messages` and `deepseek` answers `responses` without either row growing an entry. What a row is for is the part that is a fact about the product rather than about the protocol — its default address, a path of its own, and its `billing`. Product facts that only some requests can carry live on the route: `static_headers` is the fingerprint every request repeats, `per_turn_headers` is the part that changes per request. A product with either of those cannot answer a protocol it never listed, because there is nothing to synthesise them from, and `NeedsProductStyling` is the one check that refuses a `protocol`.

## Attachments

A message that carries a picture or a file is the one place the three protocols disagree about the shape of a thing they all accept. The bytes are the same at every point: an attachment block in the session names a pager buffer, the runtime hands the provider a lookup from that id to raw bytes, and encoding happens per protocol. Base64 appears on all three, but never in the same field:

| Protocol | Where the bytes go | Encoded as |
|---|---|---|
| Anthropic content blocks | an `image` or `document` block, with `source.type: "base64"` and the media type beside it; a document also carries the name as its `title` | base64 in `source.data` |
| OpenAI content blocks | a `user` message's content list: `image_url` items beside the text | a `data:<media_type>;base64,` URL in `image_url.url` |
| Ollama `images` | the message's `images` array, beside a `content` string | base64, with no prefix — that array is base64 by definition |

A file is carried only by the two block-list protocols. Neither the OpenAI nor the Ollama protocol has a document block, so a `file` block is refused there with an `errc::not_supported` naming the vendor that would take it, rather than folded into the text as if it were words. A message carrying only words is still sent as one string on every protocol, because a block list for plain text is one more shape for a vendor to be wrong about. A picture whose buffer the store has since dropped is refused at projection time rather than sent as an empty base64 string.

Which protocol a vendor speaks is its own table row's `attachments`, not its protocol: two products on the same wire format can differ, and the page reads that column (`/api/capabilities`) rather than inferring it from the protocol name. A vendor whose row states `kNone` takes no attachment at all, and a turn carrying one is refused with that answer rather than with a protocol's.

Whether the model can see a picture is not this build's question: an attachment reaches the vendor in the form the vendor accepts, and a model with no projector answers about the words. The one refusal that is this build's is the size bound — `max_payload_bytes` in [configuration.md](configuration.md) — which is stated where the attachment is made rather than by a provider on the way out.

## Field by field

| Dimension | Ollama | OpenAI compatible | Anthropic |
|-----------|--------|-------------------|-----------|
| Endpoint | `{address}/api/chat` | `{address}/chat/completions` | `{address}/messages` |
| Auth | `Authorization: Bearer` only when a key is set | same | `x-api-key`, plus `anthropic-version: 2023-06-01` on every route; a bearer is not sent |
| Streaming | NDJSON, one object per line, ends at `{"done":true}` | SSE, `data: ` lines, ends at `data: [DONE]` | SSE with an `event:` name on every frame, ends at `message_stop` |
| Model / temperature | `model`, `options.temperature` | `model`, `temperature` | `model`, `temperature` — erased when thinking is on, which the API refuses beside it |
| Token cap | not sent; Ollama's own default stands, and `max_tokens` has no effect here | `max_tokens` when set | `max_tokens` always, because the API requires one |
| Extra options | `keep_alive` is a fixed `30m` (not configurable) | nothing beyond the level below | nothing beyond the level below |
| Thinking level | top-level `think`: `false` for `none`, the level's own word otherwise, not sent for `auto` | the word goes on `reasoning_effort` unchanged, nothing for `auto` | `thinking: {type:"enabled", budget_tokens}`, absent for `auto`; the budget is the rung the level sits on: 1024 for `none` and `minimal`, 4096 for `medium` and `high`, the cap less 1024 from `xhigh` up |
| Role mapping | `user`/`assistant`/`system`/`tool`; anything else falls back to `user` | `tool_result` rewritten to `tool`; others verbatim | `tool` becomes a `user` turn holding a `tool_result` block; `system` messages are dropped because the prompt is a field |
| Assistant with tool calls | `content` sent as-is | `content` forced to `null` | `[{type:"text"}]` plus one `{type:"tool_use"}` block per call |
| Reasoning on request | sent on assistant messages as `thinking` when non-empty | sent on assistant messages as `reasoning_content` when non-empty | sent as a `thinking` block carrying the signature it came with |
| Tool result fields | `role`, `tool_name`, `tool_call_id` | `role`, `tool_call_id` | `tool_use_id` inside a `tool_result` block |
| `tool_calls.arguments` | JSON object; a string is parsed, non-JSON passed through | JSON string; an object or array is re-serialised | JSON object under `input`; a string is parsed, non-JSON passed through |
| Call assembly | one complete call per line | `index`-keyed deltas, flushed when the stream ends, sentinel or not; a call with no `index` is a call of its own when it carries an `id` | `content_block_delta` fragments of `input_json_delta.partial_json`, accumulated until `content_block_stop` |
| Reasoning on response | `message.thinking` accumulated | `delta.reasoning_content` accumulated | `thinking_delta` accumulated, with `signature_delta` kept beside it |
| Reasoning on the wire | one string under `thinking` | one string under `reasoning_content` | one block, its `signature` kept on that reasoning `OutputBlock` |
| Reasoning with signatures | n/a | a provider that signs its blocks gets `[{text, signature?}]` instead of one string, replayed verbatim when a block carries the provider's own JSON | always, since every thinking block here is signed |
| End of reply | `done_reason` on the final object | `finish_reason` on each choice | `stop_reason` on `message_delta` |
| Error inside the stream | `{"error":"..."}` raised as the request's failure | `{"error":{...}}` raised as the request's failure | an `event: error` frame raised as the request's failure |
| Error outside the stream | a non-200 body is summarized into the failure detail | same; a vendor that sends `displayMsg` has it shown in place of the log line, and its `msg`, `code` and `requestId` are logged at warning | same as the OpenAI column |
| Usage | `prompt_eval_count` / `eval_count` on the final object, plus `total_tokens` where Ollama reports it | `usage`, which the request has to ask for | `input_tokens` on `message_start`, `output_tokens` on `message_delta`; this API states no total, so none is derived |

The level names are newer than the setting they name: until `low`/`medium`/`high` existed it was a boolean, and `default` is what that switch's on-state meant while `none` is the off-state it replaced.

## What comes back

The table above covers what goes out. This is what is read from the answer, and where a field it does not name ends up.

### SSE framing

An OpenAI-compatible stream is SSE: a line is `field: value` with one optional space after the colon, a line starting with `:` is a comment, `event`/`id`/`retry` name the event rather than carry it, and the event ends at a blank line. Only `data` is read, and a payload split over several `data:` lines is joined until what they hold parses — a vendor that writes `data:{...}` with no space reads the same as one that writes `data: {...}`. Ollama's NDJSON frames nothing, so a blank line there says nothing.

`core::SseParser` (`include/pu/core/sse_parser.hpp`) is that format's implementation, and it is a pure function of the bytes fed to it: a caller tests it without a socket, and the same parser serves a chat vendor and `pu sse` because the framing belongs to the format rather than to whoever is sending. The details a caller has to know, none of which the format states:

| Question | Answer |
| --- | --- |
| A `\n` landed mid-character because the read split the sequence | The line waits for the rest of it. Handing the half on would corrupt it, so the parser holds what is incomplete until any split of the stream is whole again |
| The stream ended on a frame with no blank line | It is still delivered. A server that closes after its last `data:` line sent that line, so `Finish()` reports it rather than dropping it |
| A `retry:` field arrived | It is read and dropped. The format lets a server suggest a reconnection delay; this build reconnects on its own exponential backoff, so a parser that reported the hint would be offering a number nothing uses |
| A vendor sends newline-delimited JSON | `SetBareLinesAreEvents` makes a line with no field name an event whose payload is the line. A stream carrying a `data:` line is an event stream regardless, so the setting only decides what to do with a bare line |
| Two `data:` lines in one frame | Joined with a newline. A payload split over several lines is one payload, and the split is transport rather than content |
| A frame with no `data:` line at all | Not an event. `event` and `id` name an event, they do not make one |

### Usage

Field names are not hardcoded in the reader: `ResponseShape` (`include/pu/llm/openai_protocol.hpp`) names every comparison a reply is read with, and a provider config carries the shape its vendor speaks. The default is the OpenAI-compatible spelling, so a vendor that renames nothing states nothing. `ProviderCapabilities` is the counterpart for a request.

| Field | Where it is read from |
| --- | --- |
| the two counts the turn is shown against | `prompt_tokens` / `completion_tokens`, or Ollama's `prompt_eval_count` / `eval_count` |
| `total_tokens` | the provider's own total. An endpoint that reports none leaves it `0` rather than having it summed from the two counts above |
| the cached prompt | `prompt_tokens_details.cached_tokens` where nested, else the top-level `prompt_cache_hit_tokens`; Ollama names it `prompt_eval_cached_count` |
| the call's cost | read only from the field the product's vendor names in `Vendor::billing`, and only where it prices one |

A name left empty in a shape means the field does not exist on that vendor.

**What a call cost is a product's answer, not a protocol's.** Two vendors share the OpenAI protocol and only one of them reports a price, so the field it arrives in is a property of the product: `config::Vendor::billing` names the field and the unit, and a vendor that prices nothing leaves it `kNone`. Tencent reports `credit`, an amount of its own credits for this call — not an account balance, and not comparable to another product's number. No conversion is done anywhere, because no rate exists in this tree that could make two products' units comparable. A call a product priced at zero and a product that prices nothing are different answers: the first has a cost of `0`, the second has none, and only that distinction makes a summed total worth reading.

Ollama reports no usage object: the counts and durations ride on the final line, which is kept whole rather than filtered to a list of names.

A usage field a row here does not name is ignored rather than kept: `ChatResult` carries the counts this build understands, and `total_tokens` is recorded and shown only when the provider reported it. `pu probe` reports what a live stream actually contains, which is where an unknown field is inspected without making it part of a turn.

The opposite direction — a name `ResponseShape` declares that a reply never carried — is not tracked. A vendor that renames a field leaves the field it was read into at its default, which shows up on the reply itself: an empty `finish_reason`, a missing `usage`. `pu probe` is what tells that apart from a vendor that stopped sending the field at all, because it reports what a live stream actually contains.

A count an endpoint does not report stays `0` rather than being derived. `total_tokens` in particular is the provider's own total: summing the two counts beside it would produce a figure the provider never gave, which reads as an answer where there is none. `cached_tokens` is the prompt the provider answered from its cache, and nothing is inferred from it either.

### Reasoning blocks

A reasoning-capable vendor returns its thinking beside the answer as one or more reasoning `OutputBlock`s, each carrying the parsed `text` plus the optional `signature` an API attaches to that block. A signature must be returned verbatim on the next request; a re-serialised block fails verification.

### Completions

The request asks for one completion, so the reply is read from the first choice `index` the stream names. A vendor that sends a second index has it reported at `debug` rather than folded into the reply.

## Retries

A failure that a second try could answer differently is repeated; one that would get the same answer is not. `src/core/retry.cpp` holds the decision and `StreamingProvider::Chat` is the only caller, so every vendor gets it from one place rather than each provider deciding for itself.

| Status | Repeated | Why |
| --- | --- | --- |
| 408, 429, 500, 502, 503, 504 | yes | The request was refused for a reason that expires: load, a rate limit, a vendor restarting |
| Any other 4xx | no | The same request would be answered the same way |
| No status at all | only when the transport marks it | A deadline or a dropped connection says nothing about whether the request was valid, which is the transport's judgement to make and not this table's |

The wait before each repeat doubles from 500 ms up to an 8 s ceiling. A `Retry-After` header replaces that wait when the peer named one: the client reads the header where the response is parsed and carries it on the [error](errors.md) it throws, so the retry sees the peer's own word instead of parsing it out of the message. Only the seconds form is read -- a date names a moment, not a wait -- and a hint past a day is treated as having named nothing, past which a hint stops being a wait and becomes the peer owning the process. A vendor that wants a client to wait states a status this build repeats, and the wait is the one it asked for.

## What the provider sends that the model does not read

Every frame is walked against the keys its parser reads, and a key beside them rides the turn's own record: the dotted path it arrived at and the value it carried. An unknown block kind, an unknown event kind and a finish reason the protocol does not name are recorded the same way. The record is capped -- one value at 512 bytes, the whole record at 16 KiB, past which it says it was truncated -- so one verbose field cannot flood a turn.

The record travels on `ChatResult::unread`, through the executor into the turn's usage entry, and from there to the usage frame, to `/api/history`'s per-turn usage and to the session file. A vendor's new field is therefore data a page can render, not a silence; the [probe](commands.md) remains the tool for a full census of one stream.

A field whose shape changed is named where it is read: a string gone array degrades to absent, loudly, and the reply continues. An explicit `null` reads as absent, quietly -- that is the vendor's way of writing "not this turn".

**Retries stop once a reply reaches the reader.** As soon as text, reasoning or a tool call is added to the stored output, the turn is no longer repeated: a later failure keeps the error it raised instead of replaying the request and duplicating what the reader already saw. A retryable failure before that point is still repeated, and the refusal replay and continuation fallback use the same guard.

## Deadlines

Every request is bounded, and the bound is why a vendor that hangs is a failure rather than a wait. `BeastHttpClient` runs each operation asynchronously and drives it with `io_context::run()`, because beast's `expires_after` covers asynchronous operations only and asio's synchronous calls block where no timer can reach them. `HttpBudgets` in `include/pu/core/http_client.hpp` owns the budgets:

| Budget | Value | Bounds |
| --- | --- | --- |
| `connect` | 10s | Reaching the address: TCP and the TLS handshake |
| `write_idle` | 30s | Sending the request body; a peer that stops reading is named as a request-write stall rather than waiting for the model deadline |
| `header_idle` | 30s | Waiting for response headers |
| `stream_idle` | 300s | Waiting for the next response-body bytes — an idle deadline, not a cap on the reply, so a long answer may run for as long as it keeps producing bytes |
| `read_idle` | 30s | One catalogue or health read, which is control plane rather than a model answering |

A missed deadline is reported as its own sentence — `HTTP response body timed out after 300s` — rather than as the cancelled socket operation underneath it, since the first names something a reader can act on. The request write, response header and response body are named separately, so a stalled upload is not mistaken for a model that did not answer. A timed-out request is tried once more, but no more than twice in total; multiplying a five-minute deadline by the general retry count must not turn one stalled turn into a quarter-hour wait. NVIDIA NIM is one reason these bounds exist: several of its ids accept a connection and send no byte at all, which would otherwise hold `pu models --verify` and `pu ask` for as long as the process lived.

## Limits

No endpoint implements a capability the table above does not name. All of them stream content and accept parallel tool calls; a provider that has a reasoning signature sends it, and Anthropic does so on every thinking block. None accepts multimodal input or output.

Reasoning is stored as an ordered list of blocks, not one string, so a turn that thinks, calls a tool, then thinks again keeps that order. A block carries the `text` and an optional `signature` the provider wants replayed. Whether a block list reaches the protocol as one string or as a list is decided per provider, as the signatures row says.

### What each endpoint says about a context window

Each was asked rather than assumed, and the answers are observations that drift rather than a contract to code against. `pu models --detail caps` prints them, and that is their whole use: the page's usage reading is drawn from `model_binding.context_window` in `agents.json` rather than from here. A number worth writing there is the one this table's endpoint reports — with Tencent's caveat below in mind, since it states 1M and enforces less.

| Endpoint | Endpoint | Answer |
| --- | --- | --- |
| DeepSeek | `GET /v1/models` | `context_window: 1048576` on each model, read by the OpenAI shape |
| Ollama Cloud | `POST /api/show` | a `model_info` key ending in `context_length`; no catalogue endpoint states one, so this vendor states none to `pu` |
| Ollama Cloud | `GET /api/ps` | `401 unauthorized`, so the loaded-model window is unreachable |
| NVIDIA NIM | `GET /v1/models` | 80 models, keys are only `created`, `id`, `object`, `owned_by` — no window at all |
| NVIDIA NIM | `GET /v1/metadata` | `404 page not found` |
| Tencent | `GET /v3/config` | `data.models[].maxInputTokens`, read into the catalogue's capabilities |

Ollama's key prefix varies with the model's architecture, so a reader has to match the suffix rather than a fixed name. Measured across five models — `gptoss.`, `nemotron_h_moe.` and `gemma4.` for the first three, and none at all for `nemotron-3-ultra`, which a lookup naming `gptoss.` therefore misses.

Because the figure is advisory, a nominal one that is not what the product enforces costs a misleading bar rather than a failed turn. Tencent is the case in point: it truncates instead of refusing, so a request carrying two million characters was answered `200` with a normal reply whose counts (`prompt_tokens: 250004` against `prompt_cache_hit_tokens: 249856` plus `prompt_cache_miss_tokens: 148`) put the cache ceiling at 250,000 tokens. The vendor never said so, and nothing on the client side can detect it from the status alone — which is why the enforced figure is the one to write in `context_window` for a Tencent entry.
