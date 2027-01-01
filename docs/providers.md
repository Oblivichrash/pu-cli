# Provider differences

What each endpoint puts on the wire and how its answer is read. [layout.md](layout.md) owns the layer boundaries; this page owns the per-product and per-protocol facts.

## Product routes

| Product | Protocol | Default address |
| :------ | :------- | :-------------- |
| `ollama` | `ollama-native`, `chat-completions` | `http://localhost:11434`, `https://ollama.com/v1` |
| `openai` | `chat-completions`, `responses` | `https://api.openai.com/v1` |
| `deepseek` | `chat-completions`, `responses` | `https://api.deepseek.com/v1` |
| `deepseek` | `messages` | `https://api.deepseek.com/anthropic/v1` |
| `nim` | `chat-completions`, `responses`, `messages` | `https://integrate.api.nvidia.com/v1` |
| `workbuddy` | `chat-completions` | `https://www.workbuddy.cn/v2` |
| `llamacpp` | `chat-completions` | `http://127.0.0.1:9931/v1` |
| `anthropic` | `messages` | `https://api.anthropic.com/v1` |

Every product names a key environment variable; the route decides whether one is required (local Ollama and `llamacpp` no, hosted routes yes). `pu setup` and `pu check` read the same route table, and an undeclared product/protocol pair is refused when the configuration is read.

Product-own facts, each a descriptor in `src/products/`: `workbuddy` sends its own headers and reads `/v3/config` as its catalogue, reporting `credit`; `llamacpp` also answers `/audio/transcriptions`; `anthropic` sends `x-api-key` and `anthropic-version` and carries a reasoning token budget; all three `nim` routes keep `/v1/models` with Bearer auth and map canonical levels to `none, minimal, low, medium, high, xhigh, max` (`ultra` is refused by this product); `messages` there uses Anthropic framing without a reasoning control. All three `deepseek` routes read `/v1/models` with Bearer auth, and `chat-completions` and `responses` map levels to `none, minimal, low, medium, high, xhigh, ultra, max`; `responses` ignores `previous_response_id` and so declares `server_state = false`. `deepseek`'s `messages` route posts to `/anthropic/v1/messages` with `x-api-key` and `anthropic-version`, carrying `thinking.budget_tokens` and accepting `thinking.type` `adaptive`, `enabled` and `disabled`.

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

`responses` is a separate protocol: a turn is a list of items, the system prompt is `instructions`, tools are flat, and the reply is a stream of typed events. It carries an image as `input_image`; see [runtime.md](runtime.md#responses-api-remote-state). Reasoning is read from both `response.reasoning_summary_text.delta` and `response.reasoning_text.delta`. The canonical reasoning contract is in [reasoning-effort.md](design/reasoning-effort.md).

**`chat-completions` is a fixed subset, not a superset.** Only these are sent or read; every other OpenAI field is ignored and never forwarded. Requests: `model`, `stream` and `stream_options.include_usage` (both always `true`), `messages` (an assistant message carries `reasoning_content` under the rule in [Echoed reasoning](#echoed-reasoning)), `tools`/`function` with JSON-string arguments, and — only when configured — `temperature`, `max_tokens`, `top_p`, `frequency_penalty`, `presence_penalty`, `seed`, `stop`, `response_format` (from a response schema) and `reasoning_effort` (canonical only). Never sent: `logit_bias`, `n`, `service_tier`, `tool_choice` (`auto` is implied when tools are present), `audio`. Read from the reply: `choices[].delta` `content`, `reasoning_content`, `refusal` and `tool_calls`; `finish_reason` (`stop`, `length`, `content_filter`, `tool_calls`, `function_call`); and `usage` (`prompt_tokens`, `completion_tokens`, `total_tokens`). `id`, `object`, `created` and `system_fingerprint` are ignored.

## Echoed reasoning

A `chat-completions` or `ollama-native` request can replay the stored reasoning block of the
assistant turn that produced it, and the route decides whether it does. The echo is a property
of the request, not of a message: it rides only on a request that carries `tools`, because that
is the only request an upstream refuses over the field. DeepSeek V4 documents the rule for its
thinking mode with tools and refuses the request otherwise, Moonshot Kimi enforces the same one,
and a request without tools pays for a larger body and nothing else. `deepseek`, `workbuddy`
and `nim` on `chat-completions` echo on a tool-carrying request; `ollama-native` echoes the same
way and reads `message.thinking` back in without refusing a turn that has none. `openai`,
`llamacpp` and `ollama`'s `chat-completions` route never echo: the field is unread there, so it
would be pure body size.

A turn that carries tool calls but produced no reasoning of its own still spells the field where
the product demands it: `reasoning_echo.tool_call_fallback` names the smallest value the
upstream accepts. `deepseek` and `workbuddy` name `""`, since a missing field reads as a refusal
to the products that check. Such a turn is the common one — the streaming accumulator drops an
empty reasoning delta, so an assistant message with a tool call and no reasoning block is what
a model that thought nothing produces. A route whose upstream refuses no turn names no fallback.

`messages` is outside this rule: Anthropic replays every `thinking` block with the signature
that came beside it, whatever the request carries.

## Attachments

The session stores attachment bytes in the pager and keeps only their ids; the protocol encodes them. `chat-completions` sends `image_url` items with a `data:<media_type>;base64,` URL, `ollama-native` base64 strings in the message's `images` array, `responses` `input_image` items, and `messages` Anthropic `image` and `document` blocks. **A file is therefore sent only by the Anthropic messages protocol**; a protocol that cannot carry one refuses it instead of silently dropping it, and a dropped payload is refused rather than encoded as empty bytes. Size limits live in [configuration.md](configuration.md).

## Usage and billing

Usage has two owners: the protocol reads its own fields (Anthropic `input_tokens` and `cache_read_input_tokens`; Responses `input_tokens_details.cached_tokens`; OpenAI-compatible via `RouteSpec::usage_shape`), and the route names aliases for different shapes. An unreported count stays `0`; `total_tokens` is never summed and cache-miss tokens are not inferred.

Billing is a product fact: `Product::billing` names a reported field and its unit shared by every route of that product, and `FillProtocolConfig` hands it to every protocol that carries usage, so a route with nothing reported to price stays `—` on every product. A reported price is added to a `CostTally`, which keeps one subtotal per unit: a session that changed product mid-way, or a turn that delegated to a child on another product, holds both units rather than losing one. No layer converts units or invents a price formula, and a price naming no unit is not counted.

## Product request rewrites

A route adapter may rewrite the request after the protocol has encoded it — merging adjacent assistant tool calls, reordering messages behind their results, or dropping orphaned calls and results.

## Retries and deadlines

A transient provider failure is retried below the turn: the provider call site uses `core::RetryPolicy` (up to three attempts, 500 ms initial delay, 8 s cap, and a two-attempt ceiling for timeouts). A `Retry-After` header or a parsed upstream `retry_after` overrides the backoff. The retry set is `core::IsTimeout` — `core::timed_out`, `std::errc::timed_out` and `beast::error::timeout` — common transport conditions, `llm::provider_unavailable` and `llm::rate_limited`. A call that succeeds on a later attempt is a successful turn; only an exhausted retry reaches the provider status. The per-operation HTTP deadlines are in `src/core/beast_http_client.cpp`; the body budget is idle time, not a total-turn timer.
