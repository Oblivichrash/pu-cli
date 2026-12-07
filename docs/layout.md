# Layout

Where a file goes, which library it links, and which direction an `#include` may point.
The protocol and endpoint contract is stated in [protocol-contract.md](protocol-contract.md).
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
include/pu/                  src/
├── agent_tools/             ├── agent_tools/          # Toolbox, the tools themselves
├── app/                     ├── app/                  # main, CLI parsing
├── config/                  ├── config/               # agents.json, the endpoint model, the vendors
├── core/                    ├── core/                 # logging, platform, HTTP client, running a command
├── llm/                     ├── llm/                  # protocols, providers, streaming parser
│   └── protocols/           │   └── protocols/        # one file per wire
├── mcp/                     ├── mcp/                  # transports, JSON-RPC client
├── model/                   ├── model/                # the endpoint, the vendor, the route
├── paging/                  ├── paging/               # the buffers a session can still read
├── runtime/                 ├── runtime/              # runtime, executor, command router
│   ├── command_router.hpp   ├── serve/                # `pu serve`: listener, REST routes, WebSocket
│   ├── executor.hpp         ├── session/              # Session, Conversation, message graph
│   └── runtime.hpp          └── tools/                # the commands `pu` ships: probe, models, sse
├── session/
└── tools/
```

Two directories are called `tools`, and the distinction is who calls them. `agent_tools/`
holds the tools the model invokes: classes built against `Tool` and registered in a `Toolbox`.
`tools/` holds the commands a human or a shell invokes: `pu-probe`, `pu-models`, `pu-sse`,
plus their shared CLI entry point.

A header lives in its module's directory; `include/pu/runtime/` holds `Runtime`, `Executor`
and `CommandRouter`.

`serve/` keeps `serve_internal.hpp` in `src/serve/`: `src/app/cli_serve.cpp` is its only
reader outside the module. There is one listener per process, so no public header is needed.

`web/` is the page the server mounts, served straight from the directory the server
resolved, so adding a module means adding the file and its `<script>` tag and nothing
else. A target that names a directory, or is not there, is a `404` rather than a read of
the directory. Its module split is described in [web/ui.md](web/ui.md).

## The libraries

The build is static libraries, one per layer, each linking only the ones below it. It
branches rather than forming a single chain, and the branches are the point: a library
that does not need a session does not link one.

```
                          pu_cli
                 ┌────────────┼───────────────┐
           pu_serve     pu_sse_impl   pu_probe, pu_models
              │             │
          pu_runtime   pu_base (the same one drawn at the bottom)
         ┌────┴────┐
 pu_agent_tools  pu_mcp
         │         │
     pu_session ───┘
     ┌────┴─────┐
 pu_config  pu_paging
         │
      pu_llm
         │
      pu_base
```

`pu_probe` and `pu_models` hang off `pu_config` without touching `pu_session`, which is
why they are drawn as edges in the table below rather than in the picture. `pu_sse_impl`
sits alone above `pu_base` and below `pu_cli`: it holds the bodies of the commands
`pu` ships, which both `pu` and the standalone binaries run.

`pu_paging` links `pu_base` directly and `pu_session` links it beside `pu_config`,
which is why the bottom of the picture is a join rather than a single trunk.

`pu_base` is the bottom and holds only what has no dependencies of its own: logging,
platform, the process runner, the event parser and the HTTP client. A file in it is
linked by everything above, so a formatter for `pu sse`'s output belongs in `pu_sse_impl`
rather than at the bottom — the bottom would give `pu_llm` and `pu_paging` a formatting
they have no use for.

Read as edges rather than as a picture — from `CMakeLists.txt`:

| Library | Links |
|---|---|
| `pu_base` | nothing (the bottom) |
| `pu_llm` | `pu_base` |
| `pu_paging` | `pu_base` |
| `pu_config` | `pu_llm` |
| `pu_probe` | `pu_config` |
| `pu_models` | `pu_config` |
| `pu_session` | `pu_config`, `pu_paging` |
| `pu_mcp` | `pu_config` |
| `pu_agent_tools` | `pu_session` |
| `pu_runtime` | `pu_agent_tools`, `pu_mcp` |
| `pu_serve` | `pu_runtime` |
| `pu_sse_impl` | `pu_base` |
| `pu_cli` | `pu_serve`, `pu_sse_impl`, `pu_probe`, `pu_models` |

`pu_base` (logging, platform, process, SSE, the HTTP client) is the bottom and
`pu_cli` is the top, holding only the command layer. The `pu` executable links
`pu_cli`, and so do `pu-sse`, `pu-probe` and `pu-models` at their own levels — the
three side-tools are separate executables rather than subcommands spawned back into the
same binary. The split is what makes the layering a fact the linker checks rather than a
habit the includes happen to keep: a module that reaches upwards fails to link, and the
failure names the symbol.

`pu_config` answers what `agents.json` says — the agent table and the list of servers a
turn may reach — and with the provider-reading layers carved out it no longer reaches a
provider at all. It also holds the one rule for how a session-free tool picks a vendor,
because that rule is a reading of the table rather than of a turn, and the two binaries
that read a provider without a session would otherwise each carry their own answer to the
same question.

`pu_probe` and `pu_models` are layers of their own because each reads a provider: one
capture and two reports from the probe, one catalogue and the entry it would write from
the models layer, and no session, transcript or pager in sight in either. They sit beside
`pu_config` rather than above it, because neither needs to know what a turn is — and they
are siblings, so a helper both of them want belongs in `pu_config`, not in one of the
two.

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
`runtime.cpp`, so `pu_agent_tools` links a weak fallback that answers "no turn can run here" and
`pu_runtime` links the definition that replaces it. A tool states a question; the layer
that can answer one supplies the answer. Without that seam `ask_dir` would have to
construct a `Runtime`, which is the one upward dependency the tools would otherwise carry.
No header under `tools/` appears in that picture: the commands sit above `pu_cli`'s own
libraries and are reached only by the four executables.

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
and in one file per vendor it is not. `MakeOpenAIProvider` and `MakeOllamaProvider` share
`FillProtocolConfig`, which is why the Ollama mapping cannot drift from the OpenAI one.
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

A protocol stays what it was — the implementation of how a vendor talks. `openai` is
split into `llm/openai_protocol.{hpp,cpp}` (the protocol format) and `OpenAIProvider` (that
protocol at one address with one set of headers), because a change to the SSE parse and a
change to a vendor's headers are different changes; `ollama` keeps protocol and provider
in one class. `anthropic` is a third protocol rather than a variant of `openai`: the text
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
