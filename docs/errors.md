# Errors

What a command exits with, what it prints, and which exceptions exist. Every subcommand answers within the same five statuses, and the hierarchy below them is small enough to state in one page.

## What a command exits with, and what it prints

Every subcommand answers with the same five numeric statuses, owned at the CLI process boundary; the serve boundary maps module errors to HTTP statuses in `src/serve/error.cpp`. No central table translates `std::error_code` into a process status:

| Code | Meaning | The caller's next move |
| --- | --- | --- |
| `0` | the command did what it was asked | nothing |
| `1` | the invocation or the configuration is wrong | fix it; a retry cannot help |
| `2` | the provider refused or could not be reached | retry may work |
| `3` | the sandbox refused every tool call the turn made | change the command or the policy |
| `4` | a person stopped it | neither retry nor fix |

An SSE reply with no parseable frames is `bad_response` even on `200`. A deadline names the operation that missed it (`HTTP request write/response header/response body failed: The socket was closed due to a timeout`), keeps the Beast/asio code, and gets one fresh attempt (two in total).

A turn whose ask could not be carried (refused address or unsupported request) is `1`; a sandbox refusal the model recovered from is `0`; a refusal with no approval channel is `1`, not `3`.

stdout carries what was asked for — the reply, a model listing, a rendered config — and stderr carries everything else: notices, usage, the reason a turn failed. `pu ask "... | ..."` pipes the answer and nothing beside it.

## The frame every command runs inside

`cli::WithInitializedRuntime` loads the configuration, runs a body, and saves the session. Every subcommand that needs a `Runtime` goes through it, so initialization and persistence are stated once: a failure to initialize is `1`, because the configuration is what is wrong, and a command that returns without persisting is the exception, not the rule. The exception is `ask`, which runs the frame ephemeral and saves nothing -- one prompt, one answer, no store -- so a turn's record is read from `chat`, `serve` or the session file, never from an `ask`. A non-empty agent name overrides the configured agent for that run only.

Two signatures exist for a reason rather than for symmetry:

- `RunProbe` reads a product named on the command line without an `agents.json` entry — its address and key come from the product table, and neither the configuration nor the session is touched. That is what makes probing a product safe from inside a workspace already configured for another one.
- `RunSse` takes a URL, a method and a set of headers from the caller. A feed is not a chat turn, so nothing about it is read from `agents.json`; it borrows the runtime only for the `HttpClient` and the cancellation token.

`FormatSseEvent` is exposed rather than private because it is what a caller's pipe reads, and a pipe is testable where a socket is not.

## Checked, not thrown

A condition knowable in advance is checked (`std::optional` or `nullptr`); exceptions are for what cannot be known in advance. Every failure this project raises is a `std::system_error` carrying a `std::error_code`:

```cpp
throw std::system_error{config::errc::invalid_config, config_path + " is not JSON"};
```

`what()` reads as what was said, then what the code means (`"./.pu/agents.json is not JSON: the configuration is invalid"`); numbers belong in the first half, while the code's `message()` only says what the failure is.

One failure carries fields beside its code. `pu::http::StatusError` holds raw wire facts at the moment of throwing: status, URL, body and `Retry-After`, with an ordinary `std::error_code` identity. A boundary that needs a wire fact catches it first without RTTI:

```cpp
try {
  // provider call
} catch (const http::StatusError& e) {
  if (e.status() == 404) hint_the_model();
  const std::string& asked = e.retry_after();  // empty when none was named
  throw;
} catch (const std::system_error& e) {
  handle(e.code());
}
```

A product's business codes stay with its route and protocol provider: `ParseUpstreamFailure` in `src/llm/upstream_failure.cpp` reads an upstream `retry_after` from `StatusError::body()`, and `RouteAdapter::ClassifyError` classifies native codes, keeping `pu_core` free of provider JSON interpretation.

### A category per module

Each module owns its errc and its category beside the code that raises it, so a failure's identity is the (category, value) pair and every module names what only it can name:

```
pu::core::errc    cancelled, interrupted, invalid_url, sandbox_refused, timed_out, tls_failed, invalid_request
pu::config::errc  invalid_config
pu::llm::errc     provider_refused, provider_unavailable, rate_limited, bad_response, not_supported, incomplete_tool_call, request_too_large, upstream_busy
pu::serve::errc   invalid_body, no_such_turn, no_active_session
pu::mcp::errc     not_connected, request_timeout, malformed_reply, server_refused
pu::session::errc invalid_value, state_conflict
```

Every enumerator starts at one so a failure never compares equal to an absent code. No category overrides `default_error_condition()` or uses `error_condition`: concrete codes are compared where the decision lives, and none maps to `std::errc`. Coarse decisions belong to their boundary — CLI exit status, `src/serve/error.cpp` for HTTP status, provider call site for retry — and each new enumerator is added with its raising code and each boundary that can see it.

### Codes from other categories

A foreign code crosses unchanged: `beast_http_client.cpp` throws the beast/asio code inside `std::system_error`, and classification compares concrete codes (`core::IsTimeout` and the retry set name `beast::error::timeout` beside `core::timed_out` and `std::errc::timed_out`; `src/serve/error.cpp` reads the concrete Beast timeout code). A non-JSON request body likewise reaches the route as the parser raised it, and the route answers 400 in the parser's own words. Codes this build raises itself use `core::errc`; an error is handled where the decision lives or rethrown unchanged.

## Where a catch is allowed

A catch earns its place only by changing the control flow — returning a value, retrying, falling back, converting, or ending the process. Logging is not handling, and a catch whose whole body logs before the path carries on as if nothing happened is the shape to avoid. The three boundaries where reporting and continuing coexist:

| Boundary | Why a catch is there | What it carries |
|----------|---------------------|-----------------|
| A call site that parses | `json::parse` throwing is how a byte string says it is not JSON | the value the caller wants: a default, a fallback, a marked-invalid record |
| A background thread (`McpClient`, the WebSocket reader) | no caller exists above it to be told | the log is the report; the promise or socket carries the outcome |
| The process boundary (`main`, CLI entry points) | returning is no longer an option | the message is the entire response |

A failure that cannot be converted is raised, not answered with a plausible-looking empty value: a `tools/list` that fails is not a server with no tools, so `McpClient::ListTools` throws and `Runtime::RebuildToolbox` skips that server the way it skips one that never connected.

The process boundary catches `std::system_error` and reads `e.code()`; a second catch for `std::exception` is the answer to a failure this build does not name — a defect, not a condition — and it prints and exits rather than guessing which status the failure deserved.

`Executor::ExecuteAsync` follows that split: a provider failure or a caller stop becomes an `ExecutionResult`, while an exception from a caller callback, a malformed internal state, or another defect reaches the caller. `Executor::Execute` is a blocking adapter over that coroutine; it uses a future to carry the result or the exception back to the synchronous caller.

## An absent file is not a failure

An absent `agents.json` is an ordinary state, not a failure: `config::FindConfigPath` returns an empty string and `FindServeOptions` returns `std::nullopt`. Only `Runtime::Initialize`, which cannot continue, turns the empty path into the `Error` naming where the file goes. A function reports that it cannot answer rather than picking one caller's condition to raise.

`Runtime::Initialize` resolves the configuration in one order: an explicit path argument, then `PU_AGENTS_CONFIG`, then `./.pu/agents.json`, then the user configuration. The environment variable is checked before the conventional locations, and it is an outright failure when the file it names is missing — falling back to the conventional path would silently run against the wrong configuration.

The same holds for invariants: `Runtime::ActiveAgent` and `ConfiguredModelBinding` do not check that `Initialize` ran, because every path reaching them passes through it. A test for a condition that cannot be false asserts that the code distrusts itself.

## What a provider failure becomes

A transient provider failure is retried below the turn, not above it: a call that succeeds on a later attempt exits `0`, and only exhausted retries reach `2`. A mid-stream failure is the exception, since content already handed to `on_output` would be repeated. The retry set, backoff and deadlines live in [providers.md](providers.md#retries-and-deadlines) and [runtime.md](runtime.md#upstream-timeouts).
