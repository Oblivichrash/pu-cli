# Errors

What a command exits with, what it prints, and which exceptions exist. Every subcommand
answers within the same five statuses, and the hierarchy below them is small enough to
state in one page — it was three sections deep in a document about what the tree is made
of for a while, where nobody reading for an exit status would find it.

## What a command exits with, and what it prints

Every subcommand answers with the same five numeric statuses. The CLI owns them at the process
boundary; no shared header or runtime field carries them. The serve boundary maps module errors
to HTTP statuses in `src/serve/error_status.cpp`. No central table translates `std::error_code`
into a process status:

| Code | Meaning | The caller's next move |
| --- | --- | --- |
| `0` | the command did what it was asked | nothing |
| `1` | the invocation or the configuration is wrong | fix it; a retry cannot help |
| `2` | the provider refused or could not be reached | retry may work |
| `3` | the sandbox refused every tool call the turn made | change the command or the policy |
| `4` | a person stopped it | neither retry nor fix |

A turn whose code says the ask itself could not be carried -- an address this build refuses
before sending, a request the vendor or its protocol cannot carry -- is `1`: the provider
never saw it, and no retry mends it.

A turn the sandbox refused and the model recovered from is `0`: the refusal is advice the
model read, not the turn's outcome. A refusal whose reason is that no channel could ask for
approval is `1`, not `3`, because the command is fine and the configuration is not.

stdout carries what was asked for — the reply, a model listing, a rendered config — and
stderr carries everything else: notices, usage, the reason a turn failed. `pu ask "... | ..."`
pipes the answer and nothing beside it.

## The frame every command runs inside

`cli::WithInitializedRuntime` loads the configuration, runs a body, and saves the session.
Every subcommand that needs a `Runtime` goes through it, so initialization and persistence
are stated once: a failure to initialize is `1`, because the configuration is what is wrong,
and a command that returns without persisting is the exception, not the rule. The exception
is `ask`, which runs the frame ephemeral and saves nothing -- one prompt, one answer, no
store -- so a turn's record is read from `chat`, `serve` or the session file, never from
an `ask`. A non-empty
agent name overrides the configured agent for that run only.

Two signatures exist for a reason rather than for symmetry:

- `RunProbe` reads a product named on the command line without an `agents.json` entry — its
  address and key come from the vendor table, and neither the configuration nor the session is
  touched. That is what makes probing a vendor safe from inside a workspace already
  configured for another one.
- `RunSse` takes a URL, a method and a set of headers from the caller. A feed is not a chat
  turn, so nothing about it is read from `agents.json`; it borrows the runtime only for the
  `HttpClient` and the cancellation token.

`FormatSseEvent` is exposed rather than private because it is what a caller's pipe reads, and
a pipe is testable where a socket is not.

## Checked, not thrown

A condition the code can know in advance is checked, not thrown: an operation that can
fail visibly returns `std::optional` or `nullptr`. Exceptions are for what cannot be known
in advance — a body that does not parse, a peer that closes the socket, a provider that
answers with an error frame.

Every failure this project raises is a `std::system_error`, and the identity of a failure is
a `std::error_code` in one category:

```cpp
throw std::system_error{config::errc::invalid_config, "agents.json is not JSON"};
```

`what()` reads as what was said, then what the code means: `"agents.json is not JSON: the
configuration is invalid"`. A number that belongs in the message goes in the first half; the
code's own `message()` only ever says what the failure is.

One failure carries fields beside its code. `pu::http::StatusError` is what the HTTP client
throws when a peer answers with a status it will not pass on, and it holds what only the wire
held at the moment of throwing: the status itself, the URL that was asked, the peer's own body,
and the `Retry-After` it named. The code on it is the ordinary identity -- `rate_limited`,
`provider_unavailable`, `provider_refused` -- so every boundary that catches
`std::system_error` reads it as any other failure; a reader that wants a fact asks the field
instead of parsing the words the fact sits in:

```cpp
if (const unsigned status = http::StatusOf(e); status == 404) hint_the_model();
const std::string& asked = http::RetryAfterOf(e);   // empty when the peer named none
```

### A category per module

Each module owns its errc and its category beside the code that raises it, so a failure's
identity is the (category, value) pair and every module names what only it can name:

```
pu::core::errc    cancelled, interrupted, invalid_url, sandbox_refused
pu::config::errc  invalid_config
pu::net::errc     unreachable, timed_out, tls_failed, invalid_request
pu::llm::errc     provider_refused, provider_unavailable, rate_limited, bad_response, not_supported, incomplete_tool_call
pu::serve::errc   invalid_body, no_such_turn, no_active_session
pu::mcp::errc     not_connected, request_timeout, malformed_reply, server_refused
pu::session::errc invalid_value, state_conflict
```

A code compares equal to its enumerator and to nothing else -- including a default-constructed
one, so a failure is never mistaken for "no error" by a test for truth: every enumerator starts
at one, because zero is what an absent code carries. No category overrides
`default_error_condition()`: the standard-library default already answers with the code's own
identity, which is exactly what these categories want, and none of them maps to `std::errc`:

```cpp
if (e.code() == llm::errc::rate_limited) schedule_backoff();  // holds, no table between them
```

There is no mapping to `std::errc` and no predicate layer between the code and the decision
about it: the coarse decisions belong to the boundary that makes them. A failed turn is turned
into a numeric status when the CLI prints it; a failure escaping command setup answers `1` at the
process boundary. The HTTP status is a serve-boundary decision in `pu/serve/error_status.cpp`;
retry belongs to the provider call site, not to `core`. A new enumerator is added with the code
that raises it and with the case at each boundary that can see it; the compiler points at the
switches when the enumerators are read there.

### Codes from other categories

A foreign code — an asio or filesystem error — never crosses a boundary as it is, because its
category is not ours and no switch of ours would name it. The door is the call site that
called into the library: `beast_http_client.cpp` reads a beast/asio code into `pu::net` (or
`pu::common`, for a cancellation) before it throws, and `json::parse`'s refusal is converted
to `config::errc` or `serve::errc` where the parse is attempted. No global translator exists;
a library added later is translated at the call sites that reach it.

## Where a catch is allowed

A catch earns its place only by changing the control flow — returning a value, retrying,
falling back, converting, or ending the process. Logging is not handling, and a catch
whose whole body logs before the path carries on as if nothing happened is the shape to
avoid. The three boundaries where reporting and continuing coexist:

| Boundary | Why a catch is there | What it carries |
|----------|---------------------|-----------------|
| A call site that parses | `json::parse` throwing is how a byte string says it is not JSON | the value the caller wants: a default, a fallback, a marked-invalid record |
| A background thread (`McpClient`, the WebSocket reader) | no caller exists above it to be told | the log is the report; the promise or socket carries the outcome |
| The process boundary (`main`, CLI entry points) | returning is no longer an option | the message is the entire response |

A failure that cannot be converted is raised, not answered with a plausible-looking empty
value: a `tools/list` that fails is not a server with no tools, so `McpClient::ListTools`
throws and `Runtime::RebuildToolbox` skips that server the way it skips one that never
connected.

The process boundary catches `std::system_error` and reads `e.code()`; a second catch for
`std::exception` is the answer to a failure this build does not name — a defect, not a
condition — and it prints and exits rather than guessing which status the failure deserved.

## An absent file is not a failure

An absent `agents.json` is an ordinary state, not a failure: `config::FindConfigPath`
returns an empty string and `FindServeOptions` returns `std::nullopt`. Only
`Runtime::Initialize`, which cannot continue, turns the empty path into the `Error` naming
where the file goes. A function reports that it cannot answer rather than picking one
caller's condition to raise.

`Runtime::Initialize` resolves the configuration in one order: an explicit path argument,
then `PU_AGENTS_CONFIG`, then `./.pu/agents.json`, then the user configuration. The
environment variable is checked before the conventional locations so a test or a packaged
run can point at a fixture without a writable workspace, and it is an outright failure
when the file it names is missing — falling back to the conventional path would silently
run against the wrong configuration rather than the one the caller asked for.

The same holds for invariants: `Runtime::ActiveAgent` and `ConfiguredEndpoint` do not check
that `Initialize` ran, because every path reaching them passes through it. A test for a
condition that cannot be false asserts that the code distrusts itself.

## What a provider failure becomes

A transient provider failure is retried below the turn, not above it, and the statuses and
delays are in [providers.md](providers.md#retries). What matters here is that the retry
does not change the exit status: a call that succeeds on the second try is a `0`, and only
an exhausted retry reaches the `2` above. A mid-stream failure is the known exception —
content has already been handed to `on_output`, so a retry there would repeat it.
