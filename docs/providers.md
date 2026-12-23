# Provider differences

What each endpoint puts on the wire and how its answer is read. [layout.md](layout.md) owns the layer boundaries; this page owns the per-product and per-protocol facts.

## Ownership

- A **protocol** owns the wire: path, request body, stream framing, tool shape and attachment encoding. Shared provider implementations are named after the protocol (`chat-completions`, `messages`, `ollama-native`, `responses`), not after the product that first introduced it.
- A **product** owns its identity and the routes it speaks.
- A **route** owns one product's facts on one protocol: default address, catalogue reader, headers, key requirement, reasoning dialect, request rewrite, usage aliases and billing. It does not copy the protocol's path or attachment encoding.
- A **model catalogue** owns capabilities: tools, images, reasoning, supported canonical efforts and context window.

`products::UsageShape` names usage fields that differ on the same protocol; `products::Billing` names the field and unit of a reported cost. A model id selects a catalogue entry, not a request dialect.

A product route is implemented by a `RouteAdapter`. The adapter reads the product's catalogue, maps canonical reasoning values to native words, supplies product headers, classifies native business codes and performs the small request rewrites that belong to that product. The protocol never branches on a product id.

## Product routes

| Product | Protocol | Default address | Product facts |
|---|---|---|---|
| `ollama` | `ollama-native`, `chat-completions` | `http://localhost:11434`, `https://ollama.com/v1` | local route has an optional key; hosted route requires one |
| `openai` | `chat-completions`, `responses` | `https://api.openai.com/v1` | two routes on one account and catalogue |
| `deepseek` | `chat-completions` | `https://api.deepseek.com/v1` | its own catalogue and reasoning vocabulary |
| `nim` | `chat-completions`, `responses` | `https://integrate.api.nvidia.com/v1` | hosted NVIDIA routes; see [nvidia-nim-upstream.md](design/nvidia-nim-upstream.md) |
| `workbuddy` | `chat-completions` | `https://www.workbuddy.cn/v2` | WorkBuddy headers, `/v3/config` catalogue and reported `credit`; see [workbuddy-upstream.md](design/workbuddy-upstream.md) |
| `llamacpp` | `chat-completions` | `http://127.0.0.1:9931/v1` | local keyless server and `/audio/transcriptions` |
| `anthropic` | `messages` | `https://api.anthropic.com/v1` | `x-api-key`, `anthropic-version` and a reasoning token budget |

Every product names an environment variable for its key. The requirement belongs to the route: local Ollama and `llamacpp` do not require one, while hosted Ollama and the other hosted routes do. `pu setup` and `pu check` read the same route table.

A listed route states what the product currently declares and is the support matrix. A model binding that names an undeclared protocol is refused when the configuration is read.

## Protocol differences

| Dimension | Ollama native | OpenAI compatible | Anthropic messages |
|---|---|---|---|
| Endpoint | `{address}/api/chat` | `{address}/chat/completions` | `{address}/messages` |
| Auth | bearer when a key is set | bearer when a key is set | `x-api-key`; no bearer |
| Stream | NDJSON, ends at `done:true` | SSE, normally ends at `[DONE]` | SSE with named events, ends at `message_stop` |
| Temperature | `options.temperature` | `temperature` | `temperature`; omitted while reasoning is enabled |
| Token cap | not sent | `max_tokens` when configured | always sent because the API requires it |
| Reasoning | `think:false` for canonical `off`, otherwise the native word | `reasoning_effort` | `thinking:{type:\"enabled\",budget_tokens}` |
| Tool result | `role`, `tool_name`, `tool_call_id` | `role`, `tool_call_id` | `tool_result` block with `tool_use_id` |
| Tool arguments | JSON object | JSON string | JSON object under `input` |
| Reasoning reply | `message.thinking` | `delta.reasoning_content` | `thinking_delta`, with its signature kept beside it |
| Finish | `done_reason` | `finish_reason` | `stop_reason` |
| Usage | final `prompt_eval_count` / `eval_count` | `usage` object | `input_tokens` / `output_tokens` |

`responses` is a separate protocol: a turn is a list of items, the system prompt is `instructions`, tools are flat, and the reply is a stream of typed events. It carries an image as `input_image`; see [responses-remote-state.md](design/responses-remote-state.md).

The canonical reasoning contract and the native vocabulary observations are in [reasoning-effort.md](design/reasoning-effort.md) and [reasoning-effort-fieldnotes.md](design/reasoning-effort-fieldnotes.md).

## chat-completions protocol field support

This build treats `chat-completions` as a fixed subset, not a superset of the OpenAI Chat Completions API. Only the fields below are sent or read; every other OpenAI field is ignored and never forwarded to the endpoint.

| Category | Field | Supported | Notes |
|---|---|---|---|
| Request | `model` | yes | |
| Request | `stream` | yes | always `true` |
| Request | `stream_options.include_usage` | yes | always `true` |
| Request | `temperature` | yes | |
| Request | `max_tokens` | yes | only when configured |
| Request | `top_p` | yes | only when configured |
| Request | `frequency_penalty` | yes | only when configured |
| Request | `presence_penalty` | yes | only when configured |
| Request | `seed` | yes | only when configured |
| Request | `stop` | yes | only when configured |
| Request | `response_format` (`json_schema`) | yes | only when a response schema is set |
| Request | `reasoning_effort` | yes | canonical `NativeReasoning::kEffort` only |
| Request | `messages` | yes | |
| Request | `tools` / `function` | yes | JSON-string arguments |
| Request | `logit_bias` | no | never sent |
| Request | `n` | no | single completion only |
| Request | `service_tier` | no | never sent |
| Request | `tool_choice` | no | `auto` implied when tools are present |
| Request | `audio` | no | audio input/output not supported |
| Response | `choices[].delta.content` | yes | |
| Response | `choices[].delta.reasoning_content` | yes | |
| Response | `choices[].delta.refusal` | yes | |
| Response | `choices[].delta.tool_calls` | yes | |
| Response | `choices[].finish_reason` | yes | `stop`, `length`, `content_filter`, `tool_calls`, `function_call` |
| Response | `usage` | yes | `prompt_tokens`, `completion_tokens`, `total_tokens` |
| Response | `id`, `object`, `created`, `system_fingerprint` | no | ignored |

## Attachments

The session stores attachment bytes in the pager and keeps only their ids. The protocol encodes them:

| Protocol | Encoding |
|---|---|
| `chat-completions` | `image_url` items containing a `data:<media_type>;base64,` URL; files are refused |
| `ollama-native` | base64 strings in the message's `images` array; files are refused |
| `responses` | `input_image` items; files are refused |
| `messages` | Anthropic `image` and `document` blocks with base64 sources |

A file is therefore sent only by the Anthropic messages protocol. A protocol that cannot carry one refuses it instead of silently dropping it. A dropped payload is also refused rather than encoded as empty bytes. Size limits live in [configuration.md](configuration.md).

## Usage and billing

Usage has two owners:

- The protocol reads its own fields. Anthropic reads `input_tokens` and `cache_read_input_tokens`; Responses reads `input_tokens_details.cached_tokens`; OpenAI-compatible routes use `RouteSpec::usage_shape`.
- The route names aliases when the same protocol uses different names. The default OpenAI-compatible shape reads `prompt_tokens`, `completion_tokens`, `total_tokens`, `prompt_tokens_details.cached_tokens`, `prompt_cache_hit_tokens` and top-level `cached_tokens`.

A count the endpoint does not report stays `0`. In particular, `total_tokens` is never summed from the other counts, and cache-miss tokens are not inferred.

Billing is a product fact. `RouteSpec::billing` names the field inside the usage object and its unit; WorkBuddy reports `credit` in `credits`, while a product that reports no price leaves the cost absent. This build records a reported amount and unit. It does not convert between units or calculate a price from token counts; a future pricing formula would need an explicit route-owned policy.

## Product request rewrites

A route adapter may rewrite the request after the protocol has encoded it. WorkBuddy merges adjacent assistant tool calls, moves non-tool messages behind their results, drops orphaned calls and results, and applies the upstream `gpt-` token floor in `src/products/workbuddy/payload.cpp`.

## Retries and deadlines

A transient provider failure is retried below the turn: the provider call site uses `core::RetryPolicy` (up to three attempts, 500 ms initial delay, 8 s cap, and a two-attempt ceiling for timeouts). A `Retry-After` header or a parsed upstream `retry_after` overrides the backoff. The retry set is `core::timed_out`, common transport conditions, `llm::provider_unavailable` and `llm::rate_limited`. A call that succeeds on a later attempt is a successful turn; only an exhausted retry reaches the provider status. The per-operation HTTP deadlines are in `src/core/beast_http_client.cpp`; the body budget is idle time, not a total-turn timer.
