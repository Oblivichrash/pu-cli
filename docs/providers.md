# Provider differences

What each endpoint puts on the wire and how its answer is read. [layout.md](layout.md) owns the layer boundaries; this page owns the per-product and per-protocol facts.

## Ownership

- A **protocol** owns the wire: path, request body, stream framing, tool shape and attachment encoding. Shared provider implementations are named after the protocol (`chat-completions`, `messages`, `ollama-native`, `responses`), not after the product that first introduced it.
- A **product** owns its identity and the routes it speaks.
- A **route** owns one product's facts on one protocol: default address, catalogue override, headers, key requirement, request rewrite, usage aliases and billing. It does not copy the protocol's path, attachment shape or default catalogue reader.
- A **model catalogue** owns capabilities: tools, images, reasoning, effort words and context window.

`model::UsageShape` names usage fields that differ on the same protocol; `model::Billing` names the field and unit of a reported cost. A model id selects a catalogue entry, not a request dialect.

## Product routes

| Product | Protocol | Default address | Product facts |
|---|---|---|---|
| `ollama` | `ollama-native`, `chat-completions` | `http://localhost:11434`, `https://ollama.com/v1` | local route has an optional key; hosted route requires one |
| `openai` | `chat-completions`, `responses` | `https://api.openai.com/v1` | two routes on one account and catalogue |
| `deepseek` | `chat-completions` | `https://api.deepseek.com/v1` | its own catalogue and effort vocabulary |
| `nim` | `chat-completions`, `responses` | `https://integrate.api.nvidia.com/v1` | hosted NVIDIA routes; see [nvidia-nim-upstream.md](design/nvidia-nim-upstream.md) |
| `workbuddy` | `chat-completions` | `https://www.workbuddy.cn/v2` | WorkBuddy headers, `/v3/config` catalogue and reported `credit`; see [workbuddy-upstream.md](design/workbuddy-upstream.md) |
| `llamacpp` | `chat-completions` | `http://localhost:8080/v1` | local keyless server and `/audio/transcriptions` |
| `anthropic` | `messages` | `https://api.anthropic.com/v1` | `x-api-key` and `anthropic-version` |

Every product names an environment variable for its key. The requirement belongs to the route: local Ollama and `llamacpp` do not require one, while hosted Ollama and the other hosted routes do. `pu setup` and `pu check` read the same route table.

A listed route states what the product currently declares and is the support matrix. A model binding that names an undeclared protocol is refused when the configuration is read.

## Protocol differences

| Dimension | Ollama native | OpenAI compatible | Anthropic messages |
|---|---|---|---|
| Endpoint | `{address}/api/chat` | `{address}/chat/completions` | `{address}/messages` |
| Auth | bearer when a key is set | bearer when a key is set | `x-api-key`; no bearer |
| Stream | NDJSON, ends at `done:true` | SSE, normally ends at `[DONE]` | SSE with named events, ends at `message_stop` |
| Temperature | `options.temperature` | `temperature` | `temperature`; omitted while thinking is enabled |
| Token cap | not sent | `max_tokens` when configured | always sent because the API requires it |
| Thinking | `think:false` for `none`, otherwise the word | `reasoning_effort` | `thinking:{type:"enabled",budget_tokens}` |
| Tool result | `role`, `tool_name`, `tool_call_id` | `role`, `tool_call_id` | `tool_result` block with `tool_use_id` |
| Tool arguments | JSON object | JSON string | JSON object under `input` |
| Reasoning reply | `message.thinking` | `delta.reasoning_content` | `thinking_delta`, with its signature kept beside it |
| Finish | `done_reason` | `finish_reason` | `stop_reason` |
| Usage | final `prompt_eval_count` / `eval_count` | `usage` object | `input_tokens` / `output_tokens` |

`responses` is a separate protocol: a turn is a list of items, the system prompt is `instructions`, tools are flat, and the reply is a stream of typed events. It carries an image as `input_image`; see [responses-remote-state.md](design/responses-remote-state.md).

## Attachments

The session stores attachment bytes in the pager and keeps only their ids. Projection encodes them for the route:

| Route shape | Encoding |
|---|---|
| OpenAI content blocks | `image_url` items containing a `data:<media_type>;base64,` URL |
| Ollama native images | base64 strings in the message's `images` array |
| Anthropic blocks | reserved for image and document blocks, but the current projection refuses attachments before they are sent |

A file is therefore not sent by the current build. A dropped payload is refused rather than encoded as empty bytes. Size limits live in [configuration.md](configuration.md).

## Usage and billing

Usage has two owners:

- The protocol reads its own fields. Anthropic reads `input_tokens` and `cache_read_input_tokens`; Responses reads `input_tokens_details.cached_tokens`; OpenAI-compatible routes use `RouteSpec::usage_shape`.
- The route names aliases when the same protocol uses different names. The default OpenAI-compatible shape reads `prompt_tokens`, `completion_tokens`, `total_tokens`, `prompt_tokens_details.cached_tokens`, `prompt_cache_hit_tokens` and top-level `cached_tokens`.

A count the endpoint does not report stays `0`. In particular, `total_tokens` is never summed from the other counts, and cache-miss tokens are not inferred.

Billing is a product fact. `RouteSpec::billing` names the field inside the usage object and its unit; WorkBuddy reports `credit` in `credits`, while a product that reports no price leaves the cost absent. This build records a reported amount and unit. It does not convert between units or calculate a price from token counts; a future pricing formula would need an explicit route-owned policy.

## Product request rewrites

A route may own a request rewrite through `RouteSpec::normalize_request`; the common protocol does not name a product. WorkBuddy's rewrite lives in `src/products/workbuddy/payload.cpp` and:

- merges adjacent assistant tool calls,
- moves non-tool messages behind their tool results,
- drops orphaned calls and results,
- applies the upstream token floor for the model ids that require it.

The reasoning rewrite and business-code classification live beside it in `src/products/workbuddy/`.

## Reading a stream

`core::SseParser` owns SSE framing. It joins multiple `data:` lines, accepts a final frame without a blank line, ignores `event`, `id` and `retry`, and can treat bare lines as events for NDJSON. A frame with no parseable data is a `bad_response`, not an empty reply.

OpenAI-compatible parallel tool calls are accumulated by `index`, falling back to the call id. `[DONE]` ends the visible stream; without it, a tool call whose arguments never became valid JSON is dropped.

Unknown keys, block kinds, event kinds and finish reasons are recorded in the turn's unread field with their dotted path and value. The record is capped at 512 bytes per value and 16 KiB per turn. `pu probe` remains the full census tool.

## Retries and deadlines

`src/core/retry.cpp` decides whether a failure is worth repeating. `408`, `429`, `500`, `502`, `503` and `504` are retried; other `4xx` responses are not. The wait doubles from 500 ms to an 8 s ceiling, and a valid `Retry-After` replaces it.

`HttpBudgets` bounds each request phase:

| Budget | Value | Bounds |
|---|---:|---|
| `connect` | 10s | TCP and TLS |
| `write_idle` | 30s | request body |
| `header_idle` | 30s | response headers |
| `stream_idle` | 300s | idle time between body bytes |
| `read_idle` | 30s | catalogue or health read |

A timed-out request gets one fresh attempt, not the full retry count. Retries stop once text, reasoning or a tool call has reached the reader.

## Adding a product or protocol

A product is a directory under `src/products/<product>/`, one static library, and one explicit entry in `src/products/registry.cpp`. Most products need one `ListedRoute`; a product with a different catalogue, headers, request rewrite, usage shape or billing declares those on its route.

A protocol is one file under `src/llm/protocols/`, one `ProtocolSpec` row, and a provider only when its stream needs a different parser. The protocol owns the path and body; the route reads them rather than copying them.

The measured effort vocabularies are in [reasoning-effort.md](design/reasoning-effort.md), and the model-capability boundary is in [model-capabilities.md](design/model-capabilities.md).

## Observed context windows

These are observations, not limits enforced by the build:

| Endpoint | Observation |
|---|---|
| DeepSeek | `context_window: 1048576` in `/v1/models` |
| Ollama `chat-completions` | no reachable catalogue field for the window |
| NVIDIA NIM | no window in `/v1/models` |
| WorkBuddy | `maxInputTokens` in `/v3/config`; the enforced ceiling is lower than the published value |

`pu models --detail caps` prints the current observation. `model_binding.context_window` is the value used by the page's usage reading.
