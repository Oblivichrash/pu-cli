# Layout

Where a file goes, which library it links, and which direction an `#include` may point.
The endpoint and protocol contract is stated in [configuration.md](configuration.md#endpoint-and-protocol-contract).
These are the three facts a contributor needs before writing the first line of a new
module.

The layering is enforced by the linker and stated here so a build failure says where a new
file belongs.

## Tech Stack

What each dependency is for:

- **Boost.Beast** — HTTP/WebSocket server (`pu serve`) and HTTP client (`BeastHttpClient`), built on top of **Boost.Asio**.
- **Boost.Asio** — asynchronous I/O core underneath Beast.
- **Boost.JSON** — JSON parsing/serialization (config, session persistence, WebSocket protocol, MCP, REST API).
- **Boost.ProgramOptions** — CLI option parsing.
- **OpenSSL** — TLS for `https://`/`wss://` connections in `BeastHttpClient`.
- **spdlog** — structured logging.

All JSON goes through `boost::json::value`; `include/pu/core/json.hpp` is a thin layer
over it (`parse`, `serialize`, `ValueOrDefault`, `HasKey`, `PrettyPrint`) so the fallback
for an absent member lives in one place. Each helper carries its own contract where it is
declared, and the rule for every JSON surface — config, a stream frame, a config file
missing a field degrades the same way a stream frame does — is stated in
[errors.md](errors.md).

## The tree

The tree is layered bottom-up: `core/` holds dependency-free base utilities, the domain
modules sit beside it, and the orchestration layer lives in `runtime/`.

```
src/
├── agent_tools/          # Toolbox, the tools the model invokes
├── app/                  # main, CLI parsing and the commands the shell invokes
├── config/               # agents.json, the endpoint model, the vendors
├── core/                 # logging, platform, HTTP client, running a command
├── llm/                  # protocols, providers, streaming parser
│   └── protocols/        # one file per wire
├── mcp/                  # transports, JSON-RPC client
├── model/                # the endpoint, the vendor, the route
├── paging/               # the buffers a session can still read
├── runtime/              # runtime, executor, command router
├── serve/                # `pu serve`: listener, REST routes, WebSocket, server registry
├── session/              # Session, Conversation, message graph, pager
└── tools/                # the command bodies: probe, models, sse
```

Two directories are called `tools`, and the distinction is who calls them. `agent_tools/`
(`src/agent_tools/` and `include/pu/agent_tools/`) holds the tools the model invokes: classes
built against `Tool` and registered in a `Toolbox`. `tools/` (`src/tools/` and
`include/pu/tools/`) holds the bodies of the commands a human or a shell invokes; `app/` owns
their flags and their entry point.

The `include/pu/` tree mirrors `src/` with three standing exceptions: `include/pu/http/` is
header-only, so it has no `src/http/`; `include/pu/llm/protocol_spec.hpp` is the family-level
header for the files in `src/llm/protocols/`; and `include/pu/paging/origin.hpp` has its
implementation in `src/paging/paging.cpp`.

`src/serve/serve_server.cpp` owns the server lifecycle; `cli_dispatch.cpp` only calls
`pu::serve::RunServer`. The whole server lives under `src/serve/`.

`web/` is the page the server mounts, served straight from the directory the server
resolved. Scripts are grouped into `core/`, `blocks/`, `input/`, `shell/` and `stream/`
by responsibility; the directories are a map, not a module system, and the load order in
`web/index.html` stays the dependency order. Adding a module means adding the file, its
`<script>` tag, and making it visible to the recursive CMake asset dependency and the
page-rule test. A target that names a directory, or is not there, is a `404` rather than a
read of the directory. Its module split is described in [web/ui.md](web/ui.md).

## The libraries

The build is static libraries, one per layer, each linking only the ones below it. It
branches where two independent consumers need it — `pu_agent_tools` and `pu_mcp`, for
example — but a library with one consumer is compiled into that consumer rather than
kept as a target of its own.

```
            pu_cli
              │
           pu_serve
              │
          pu_runtime
          ┌────┴────┐
   pu_agent_tools  pu_mcp
          │         │
      pu_session ───┘
          │
      pu_config
          │
       pu_llm
          │
       pu_base
```

The command bodies for `probe`, `models` and `sse` are compiled into `pu_cli`; they are not
libraries of their own. `pu_cli` is the one top layer, and the `pu` executable is its only
entry point: there is no second binary that reaches a layer below it.

`pu_base` is the bottom and holds only what has no dependencies of its own: logging,
platform, the process runner, the event parser, the HTTP client and the config error
category that lower layers throw. Its header may still name the module that owns the
concept. A file in it is linked by everything above, so a formatter for `pu sse`'s output
belongs in `pu_cli` rather than at the bottom — the bottom would give `pu_llm` a formatting
it has no use for.

Read as edges rather than as a picture — from `CMakeLists.txt`:

| Library | Links |
|---|---|
| `pu_base` | nothing (the bottom) |
| `pu_llm` | `pu_base` |
| `pu_config` | `pu_llm` |
| `pu_session` | `pu_config` (and compiles `src/paging/`) |
| `pu_mcp` | `pu_config` |
| `pu_agent_tools` | `pu_session` |
| `pu_runtime` | `pu_agent_tools`, `pu_mcp` |
| `pu_serve` | `pu_runtime` |
| `pu_cli` | `pu_serve` |

`pu_config` answers what `agents.json` says — the agent table, the summary a reader prints,
and the list of servers a turn may reach — and with the provider-reading layers carved out
it no longer reaches a provider at all. It also holds the one rule for how a session-free
command picks a vendor, because that rule is a reading of the table rather than of a turn.

`probe` and `models` read a provider without a session: one capture and two reports from
the probe, one catalogue and the entry it would write from the models layer. Their bodies
sit in `src/tools/` and their flags in `src/app/`; keeping them in `pu_cli` is what removes a
second entry point without moving their code to a layer that would have to know about a turn.

## Dependency direction

Includes point one way: `core/` is a leaf, `config/` and `llm/` build on it, and `mcp/`,
`agent_tools/`, `session/`, and the orchestration headers build on those. No directory
includes one that sits above it, and `config/` in particular never reaches `mcp/`.

The rule holds because a record belongs to the layer that *parses* it, not the layer that
*uses* it. `config/mcp_server.hpp` and `config/security_policy.hpp` are leaf headers
holding plain data — `McpServerConfig` (read from `agents.json`) and `SecurityPolicy` — so
`mcp/client.hpp` and `agent_tools/tool.hpp` include them rather than the reverse. Before
the split both were declared next to their consumers, which made `agent_tools/` depend on
`config/` depending on `mcp/`: a cycle that pulled the whole transport layer into any
header naming a `Tool`.

### The one link that goes the other way

`pu_agent_tools` calls `RunDelegatedTurn`, declared in `agent_tools/delegation.hpp` and defined in
`runtime.cpp`, so a tool states a question and the layer that can answer one supplies the answer.
Without that call `ask_dir` would have to construct a `Runtime`, which is the one upward dependency
the tools would otherwise carry. No header under `tools/` appears in that picture: the commands sit
above `pu_cli`'s own libraries and are reached only by the four executables.

## Gates, protocols and providers

Three facts about a vendor that look alike are three different things: a **protocol** is
*how to talk*, a **vendor** is *which product*, and a connection is *where*.

`model/vendor.hpp` holds the middle one: `VendorId` names the vendors a build carries,
`Vendor` is `{id, name, api_key_env, key_required, prefixes_agent_name, billing, protocols}`,
and `Vendors()` / `FindVendor()` / `VendorForId()` answer from one explicit table. A
fourth kind of fact sits inside the first: a product may answer more than one **protocol**, so
`protocols` is an array of `RouteSpec` — a protocol, its default address, the catalogue it
answers with, and the product facts that ride a specific route: `billing`,
`transcription_path`, `attachments`, and the two halves of a client fingerprint it may
have to send, `static_headers` and `per_turn_headers`. The path it is reached at, the
provider that answers it and the probe body it takes are the protocol's, and a route reads
them from the protocol rather than copying them: a route that copied them could disagree
with the protocol it names. Every vendor lives in
`src/llm/vendor_table.cpp` with its neighbours: a vendor is mostly a table row plus the
mapping from the endpoint config to its protocol's config, and those mappings are only
readable as a set — side by side, a field one vendor fills and another drops is visible,
and in one file per vendor it is not. The makers share `FillProtocolConfig`, which is why
the Ollama mapping cannot drift from the OpenAI one.
The rows that take everything their protocol offers are written through `ListedRoute`, which
spells the catalogue out once, so a maker added to `RouteSpec` reaches every such row
rather than the ones a tired hand remembered. The three that differ — `openai` with
its second route, `tencent` with three protocols and its own makers, `llamacpp` with a
transcription path — stay written out where the difference is.

A row lists what is unusual, not what is permitted: `model::EffectiveRoute` answers for a protocol
a product never listed by assembling one from the protocol table and caching it, so the only
question left is whether the product can speak it at all — `NeedsProductStyling`, which is
true for a product whose requests must carry `static_headers` or `per_turn_headers` and
which lists no route for the protocol asked for. That is the one `protocol` an endpoint may not
name, and it is refused at load rather than fallen back from.

The table and the readers live in one library. `model/` holds the endpoint, the vendor and
the route; `llm/` holds the providers and the rows that name them. The rows need the
factories and the factories need the endpoint, so the two directories are one layer and
`pu_llm` is the target that holds both. A program reads the table without installing
anything: `model::Vendors()` answers from the one table there is.

Billing follows the same split. What a call costs is read in the protocol layer, through
`ResponseShape`: one vendor names the field `credit`, another names nothing at all, and
the difference never leaves `TokenUsage::credit`. The upper layers never branch on which
vendor is in use — there is no `if (cfg.vendor == kTencent)` in the code above the
protocol, and a turn's usage is the sum over every round its tool loop ran, accumulated in
the executor.

`agents.json` names a vendor through `vendor`, and a missing or unknown name is refused
rather than defaulted, so an endpoint never reaches an address its author did not choose. The
field is what a stored config carries; `EndpointTypeName()` / `ParseEndpointType()` are
gone, and one parser resolves the name.

A protocol stays what it was — the implementation of how a vendor talks. `openai` and
`ollama` each keep their protocol and provider in one class; a change to the SSE parse and a
change to a vendor's headers are therefore separate facts, one in the protocol and one in
the route table. `anthropic` is a third protocol rather than a variant of `openai`: the text
arrives as a list of content blocks rather than one string, the frame type is named by the
SSE `event:` field rather than a field inside the JSON, the system prompt is a request
field rather than a message, and the key travels in `x-api-key` rather than a bearer.
`AnthropicProvider` is therefore the one place in the layer where two representations of a
message meet, and it is the file to read first when that translation goes wrong. A product
that offers more than one protocol is the `protocols` array above rather than a layer between
the vendor and the protocol: `tencent` answers `chat` at `/v2` and `messages` at `/v1`,
and `openai` answers `chat` and `responses`, with the endpoint's `protocol` choosing which. The
first route is the default the wizard writes into `protocol`; a runtime endpoint always names
one. [providers.md](providers.md) is the per-field table.

## Adding one

| What | Where it lands |
|---|---|
| A new vendor | A row in `src/llm/vendor_table.cpp`; a product that speaks an existing protocol needs no new class. The recipe in full is under [Gates, protocols and providers](#gates-protocols-and-providers) below. |
| A new module directory | A new CMake target at the layer it belongs to, linking only downward, plus its `include/pu/<module>/` beside its `src/<module>/`. |
| A new file in an existing module | That module's directory. Nothing else changes. |
