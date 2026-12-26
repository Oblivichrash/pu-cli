# Provider differences

What each endpoint puts on the wire and how its answer is read. [layout.md](layout.md) owns the layer boundaries; this page owns the per-product and per-protocol facts.

## Product routes

| Product | Protocol | Default address | Product facts |
|---|---|---|---|
| `ollama` | `ollama-native`, `chat-completions` | `http://localhost:11434`, `https://ollama.com/v1` | local route has an optional key; hosted route requires one |
| `openai` | `chat-completions`, `responses` | `https://api.openai.com/v1` | two routes on one account and catalogue |
| `deepseek` | `chat-completions`, `responses` | `https://api.deepseek.com/v1` | OpenAI-compatible catalogue and reasoning vocabulary |
| `deepseek` | `messages` | `https://api.deepseek.com/anthropic/v1` | Anthropic framing at `/anthropic/v1/messages` with a reasoning budget; catalogue stays at `/v1/models` |
| `nim` | `chat-completions`, `responses`, `messages` | `https://integrate.api.nvidia.com/v1` | hosted NVIDIA routes; `messages` uses Anthropic framing without a reasoning control |
| `workbuddy` | `chat-completions` | `https://www.workbuddy.cn/v2` | WorkBuddy headers, `/v3/config` catalogue and reported `credit`; see [workbuddy-upstream.md](design/workbuddy-upstream.md) |
| `llamacpp` | `chat-completions` | `http://127.0.0.1:9931/v1` | local keyless server and `/audio/transcriptions` |
| `anthropic` | `messages` | `https://api.anthropic.com/v1` | `x-api-key`, `anthropic-version` and a reasoning token budget |

Every product names a key environment variable; the route decides whether one is required (local Ollama and `llamacpp`: no; hosted Ollama and other hosted routes: yes). `pu setup` and `pu check` read the same route table, and an undeclared product/protocol pair is refused when the configuration is read.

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

`responses` is a separate protocol: a turn is a list of items, the system prompt is `instructions`, tools are flat, and the reply is a stream of typed events. It carries an image as `input_image`; see [docs/runtime.md](runtime.md#responses-api-remote-state). Reasoning is read from both `response.reasoning_summary_text.delta` and `response.reasoning_text.delta`.

The canonical reasoning contract and native vocabularies are in [reasoning-effort.md](design/reasoning-effort.md) and [reasoning-effort-fieldnotes.md](design/reasoning-effort-fieldnotes.md).

### Hosted NVIDIA routes

All three `nim` routes keep `/v1/models` with Bearer auth as their catalogue. The catalogue reader projects `supports_structured_output`, `supports_thinking`, `supported_endpoints` and `context_window`, and drops `embedding`, `ranking` and `ranking-vlm` types plus entries whose `supported_endpoints` include `/v1/decisions` or `/v1/systemone`. `context_window` is model-specific.

- `chat-completions`: `POST /v1/chat/completions` (default); reasoning streams in `choices[].delta.reasoning_content`.
- `responses`: `POST /v1/responses`; reasoning streams in `response.reasoning_text.delta` (with `response.reasoning_text.done`), followed by `data: [DONE]` after `response.completed`. NIM responses may return `tool_calls[].function.arguments` as an object rather than a JSON string; the client tolerates both shapes and passes them through unchanged.
- `messages`: `POST /v1/messages`, Anthropic framing (`x-api-key`, `anthropic-version`) with no reasoning control. The endpoint validates Anthropic-shaped requests, but catalogue model ids tried with `NVIDIA_API_KEY` return `404 model not found`; the route is a protocol surface without a verified model binding.

The `chat-completions` and `responses` routes map canonical reasoning levels to `none, minimal, low, medium, high, xhigh, max`; `ultra` is refused by this product. The hosted serving plane exposes no registry, entity or profile service; those describe separate artifacts and must not be merged into `/api/catalogue` without a verified identity mapping. Fields without a consumer stay in `ModelEntry::raw`.

### DeepSeek routes

All three `deepseek` routes read `/v1/models` with Bearer auth as their catalogue. `chat-completions` and `responses` both use `https://api.deepseek.com/v1` and map canonical levels to `none, minimal, low, medium, high, xhigh, ultra, max`; `responses` streams reasoning in `response.reasoning_text.delta` and ignores `previous_response_id`, so the route declares `server_state = false`.

`messages` uses `https://api.deepseek.com/anthropic/v1`, posting to `/anthropic/v1/messages` with `x-api-key` and `anthropic-version`. It carries `thinking.budget_tokens` when a reasoning budget is requested and accepts `thinking.type` `adaptive`, `enabled` and `disabled`.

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

Usage has two owners: the protocol reads its own fields (Anthropic `input_tokens` and `cache_read_input_tokens`; Responses `input_tokens_details.cached_tokens`; OpenAI-compatible via `RouteSpec::usage_shape`), and the route names aliases for different shapes. The default OpenAI-compatible shape reads `prompt_tokens`, `completion_tokens`, `total_tokens`, `prompt_tokens_details.cached_tokens`, `prompt_cache_hit_tokens` and top-level `cached_tokens`. An unreported count stays `0`; `total_tokens` is never summed and cache-miss tokens are not inferred.

Billing is a product fact: `Product::billing` names a reported field and its unit shared by every route of that product (WorkBuddy reports `credit` in `credits`). No unit conversion or price formula exists.

## Product request rewrites

A route adapter may rewrite the request after the protocol has encoded it. WorkBuddy merges adjacent assistant tool calls, moves non-tool messages behind their results, drops orphaned calls and results, and applies the upstream `gpt-` token floor in `src/products/workbuddy/payload.cpp`.

## Retries and deadlines

A transient provider failure is retried below the turn: the provider call site uses `core::RetryPolicy` (up to three attempts, 500 ms initial delay, 8 s cap, and a two-attempt ceiling for timeouts). A `Retry-After` header or a parsed upstream `retry_after` overrides the backoff. The retry set is `core::IsTimeout` — `core::timed_out`, `std::errc::timed_out` and `beast::error::timeout` — common transport conditions, `llm::provider_unavailable` and `llm::rate_limited`. A call that succeeds on a later attempt is a successful turn; only an exhausted retry reaches the provider status. The per-operation HTTP deadlines are in `src/core/beast_http_client.cpp`; the body budget is idle time, not a total-turn timer.
