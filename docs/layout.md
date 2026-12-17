# Layout

Where a file goes, which library it links, and which direction an `#include` may point. The endpoint and protocol contract is stated in [configuration.md](configuration.md#model-binding-and-protocol-contract). These are the three facts a contributor needs before writing the first line of a new module.

The layering is enforced by the linker and stated here so a build failure says where a new file belongs.

## Tech Stack

What each dependency is for:

- **Boost.Beast** — HTTP/WebSocket server (`pu serve`) and HTTP client (`BeastHttpClient`), built on top of **Boost.Asio**.
- **Boost.Asio** — asynchronous I/O core underneath Beast.
- **Boost.JSON** — JSON parsing/serialization (config, session persistence, WebSocket protocol, MCP, REST API).
- **Boost.ProgramOptions** — CLI option parsing.
- **OpenSSL** — TLS for `https://`/`wss://` connections in `BeastHttpClient`.
- **spdlog** — structured logging.

All JSON goes through `boost::json::value`; `include/pu/core/json.hpp` is a thin layer over it (`parse`, `serialize`, `ValueOrDefault`, `HasKey`, `PrettyPrint`) so the fallback for an absent member lives in one place. Each helper carries its own contract where it is declared, and the rule for every JSON surface — config, a stream frame, a config file missing a field degrades the same way a stream frame does — is stated in [errors.md](errors.md).

## The tree

One directory under `src/` is one module, and each module owns its CMake target: the sources are listed by hand in the module's `CMakeLists.txt` -- a new file is one reviewed line -- and each module links only the modules it reads. `vendors/` is the one directory that owns several small targets: each product has its own subdirectory and static library, while the parent directory owns their explicit registry. The tree is layered bottom-up — `core/` holds dependency-free primitives, the domain modules stack above it, the integrations hang off the layers they read, and the orchestration lives in `runtime/`.

```
src/
├── tools/          # integration: the tools the model invokes
├── cli/                  # the commands a human or a shell invokes, their flags and output
├── config/               # agents.json: entries, setup, the endpoint they name
├── core/                 # logging, platform, HTTP client, SSE, retry; the lowest error categories
├── llm/                  # the providers, the protocols, the model-binding value objects
│   ├── model/            # the endpoint, the vendor vocabulary, the route shape
│   └── protocols/        # one file per wire
├── vendors/              # one directory and static library per product, plus the registry
├── mcp/                  # integration: transports, JSON-RPC client
├── runtime/              # runtime, executor, command router
├── serve/                # `pu serve`: listener, REST routes, WebSocket, server registry
├── session/              # Session, Conversation, message graph, usage
│   └── paging/           # the buffers a session can still read
└── main.cpp              # the executable's entry point
```

`tools/` keeps the tools the model invokes — classes built against `Tool` and registered in a `Toolbox`. The commands a human invokes live in `cli/` beside their flags, so the one name `tools` says one thing again.

The `include/pu/` tree is what another module may include, and nothing wider: a header only its own module and its tests read lives under `src/<module>/`, and a test includes it through the src tree. Implementation-only headers live under their `src/<module>/` directory. `include/pu/llm/protocol_spec.hpp` is the family-level header for `src/llm/protocols/`, and `include/pu/paging/origin.hpp` has its implementation in `src/session/paging/paging.cpp`.

`src/serve/serve_server.cpp` owns the server lifecycle; `cli_dispatch.cpp` only calls `pu::serve::RunServer`. The whole server lives under `src/serve/`.

`web/` is the page the server mounts, served straight from the directory the server resolved. Scripts are grouped into `core/`, `blocks/`, `input/`, `shell/` and `stream/` by responsibility; the directories are a map, not a module system, and the load order in `web/index.html` stays the dependency order. Adding a module means adding the file, its `<script>` tag, and making it visible to the recursive CMake asset dependency and the page-rule test. A target that names a directory, or is not there, is a `404` rather than a read of the directory. Its module split is described in [web/ui.md](web/ui.md).

## The modules

The build is static libraries, one per module, each linking only the ones its table row names. The table is the whole build's shape, read as edges rather than as a picture:

| Module | Links | Holds |
|---|---|---|
| `pu_core` | nothing (the bottom) | logging, platform, the process runner, the HTTP client, the event parser, the lowest error categories |
| `pu_llm_base` | `pu_core` | the providers, their protocols, and the model-binding value objects |
| `pu_vendor_*` | `pu_llm_base` | one product descriptor and its product facts |
| `pu_vendor_registry` | all `pu_vendor_*`, `pu_llm_base` | the explicit vendor list and the `model::Vendors()` / `EffectiveRoute()` readers |
| `pu_llm` | `pu_llm_base`, `pu_vendor_registry` | the public LLM-facing aggregate target |
| `pu_config` | `pu_llm` | what `agents.json` says: the agent table, the summary, the servers a turn may reach |
| `pu_session` | `pu_config` | the conversation graph, usage, the pager |
| `pu_mcp` | `pu_core`, `pu_config` | integration: MCP servers over stdio and HTTP |
| `pu_tools` | `pu_session` | integration: the tools the model invokes |
| `pu_runtime` | `pu_session`, `pu_mcp`, `pu_tools` | the executor, the command router, the toolbox assembly |
| `pu_serve` | `pu_runtime` | the page and the API a browser talks to |
| `pu_cli` | `pu_serve` | the commands, their flags, their output |

`pu_cli` is the one top layer, and the `pu` executable is its only entry point: there is no second binary that reaches a layer below it. `probe` and `models` read a provider without a session — one capture and two reports from the probe, one catalogue and the entry it would write from the models layer — and live in `pu_cli` because that is what removes a second entry point without moving their code to a layer that would have to know about a turn.

`pu_core` holds only what has no dependencies of its own. Its headers may still name the module that owns the concept, and it compiles the error categories of the lower layers that raise them: `config::errc` is raised in `llm` (a vendor refusing an endpoint the configuration described), so its category lives in `core`. A file in the bottom is linked by everything above, so a formatter for `pu sse`'s output belongs in `pu_cli` rather than at the bottom — the bottom would give `pu_llm` a formatting it has no use for.

### Adding a module

A module that talks to an external system — `mcp` today, `oidc` when it arrives — is a directory beside the other integrations, an `add_library` block in `CMakeLists.txt`, and a consumer in `runtime`. Nothing else moves: the sources are listed by hand in that block, the public headers go in `include/pu/<module>/`, the error category it raises compiles into the lowest module that raises it, and the dependency edge names only what the module actually reads.

## Dependency direction

Includes point one way: `core/` is a leaf, `config/` and `llm/` build on it, and `mcp/`, `tools/`, `session/`, and the orchestration headers build on those. No directory includes one that sits above it, and `config/` in particular never reaches `mcp/`.

The rule holds because a record belongs to the layer that *parses* it, not the layer that *uses* it. `config/mcp_server.hpp` and `config/security_policy.hpp` are leaf headers holding plain data — `McpServerConfig` (read from `agents.json`) and `SecurityPolicy` — so `mcp/client.hpp` and `tools/tool.hpp` include them rather than the reverse. Before the split both were declared next to their consumers, which made `tools/` depend on `config/` depending on `mcp/`: a cycle that pulled the whole transport layer into any header naming a `Tool`.

### Delegation

`ask_dir` asks through `ToolContext::delegate`, a callback supplied by `Executor` and bound to `Runtime::Delegate`. The tool states a question; the layer that can answer one supplies the answer. No implementation-only header declared by a lower layer is implemented by a higher layer.

## Gates, protocols and providers

Three facts about a vendor that look alike are three different things: a **protocol** is *how to talk*, a **vendor** is *which product*, and a connection is *where*.

`model/vendor.hpp` holds the middle one: `VendorId` names the vendors a build carries, `Vendor` is `{id, name, api_key_env, key_required, prefixes_agent_name, billing, protocols}`, and `Vendors()` / `FindVendor()` / `VendorForId()` answer from one explicit table. A fourth kind of fact sits inside the first: a product may answer more than one **protocol**, so `protocols` is an array of `RouteSpec` — a protocol, its default address, the catalogue it answers with, and the product facts that ride a specific route: `billing`, `transcription_path`, `attachments`, and the two halves of a client fingerprint it may have to send, `static_headers` and `per_turn_headers`. The path it is reached at, the provider that answers it and the probe body it takes are the protocol's, and a route reads them from the protocol rather than copying them: a route that copied them could disagree with the protocol it names. Every vendor lives in its own directory and static library under `src/vendors/` and is listed explicitly in `src/vendors/registry.cpp`; self-registering static initializers are deliberately absent, so the order in `/api/vendors` and `pu setup` is a fact you can read. The directory names the vendor, so its files do not repeat the prefix: a product with only a descriptor has `descriptor.cpp`, while a product with more than one concern gives each concern its own file. Most descriptors are one `ListedRoute` call; `openai` with its second route, `tencent` with its own listing and request headers, and `llamacpp` with a transcription path stay written out where the difference is. The makers share `FillProtocolConfig`, which is why the Ollama mapping cannot drift from the OpenAI one.

A row lists what is unusual, not what is permitted: `model::EffectiveRoute` answers for a protocol a product never listed by assembling one from the protocol table and caching it, so the only question left is whether the product can speak it at all — `NeedsProductStyling`, which is true for a product whose requests must carry `static_headers` or `per_turn_headers` and which lists no route for the protocol asked for. That is the one `protocol` an endpoint may not name, and it is refused at load rather than fallen back from.

The public API and its readers stay stable. `src/llm/model/` holds the endpoint and the public vocabulary; `src/llm/` holds the providers and protocols. Vendor descriptors live in `pu_vendor_*` static libraries, and `pu_vendor_registry` implements the `model::Vendors()` / `EffectiveRoute()` readers. `pu_llm` remains the aggregate public target, so the rest of the program still reads one API.

Billing follows the same split. What a call costs is read in the protocol layer, through `ResponseShape`: one vendor names the field `credit`, another names nothing at all, and the difference never leaves `TokenUsage::credit`. The upper layers never branch on which vendor is in use — there is no `if (cfg.vendor == kTencent)` in the code above the protocol, and a turn's usage is the sum over every round its tool loop ran, accumulated in the executor.

`agents.json` names a vendor through `vendor`, and a missing or unknown name is refused rather than defaulted, so an endpoint never reaches an address its author did not choose. The field is what a stored config carries, and one parser resolves the name.

A protocol stays what it was — the implementation of how a vendor talks. `openai` and `ollama` each keep their protocol and provider in one class; a change to the SSE parse and a change to a vendor's headers are therefore separate facts, one in the protocol and one in the route table. `anthropic` is a third protocol rather than a variant of `openai`: the text arrives as a list of content blocks rather than one string, the frame type is named by the SSE `event:` field rather than a field inside the JSON, the system prompt is a request field rather than a message, and the key travels in `x-api-key` rather than a bearer. `AnthropicProvider` is therefore the one place in the layer where two representations of a message meet, and it is the file to read first when that translation goes wrong. A product that offers more than one protocol is the `protocols` array above rather than a layer between the vendor and the protocol: `openai` and `nvidia` answer `chat` and `responses`, with the endpoint's `protocol` choosing which. `tencent` carries one `chat-completions` route from `https://www.workbuddy.cn/v2`; see [tencent-workbuddy-upstream.md](design/tencent-workbuddy-upstream.md). The first route is the default the wizard writes into `protocol`; a runtime endpoint always names one. [providers.md](providers.md) is the per-field table.

## Adding one

| What | Where it lands |
|---|---|
| A new vendor | A directory `src/vendors/<vendor>/` with its own `CMakeLists.txt` and `pu_vendor_<vendor>` static library, one line in `src/vendors/registry.cpp`, and a row in the public vendor API. A product that speaks an existing protocol needs no new class. |
| A new module directory | A directory under `src/`, an `add_library` block in `CMakeLists.txt` naming its sources and the edges it reads, and `include/pu/<module>/` beside it. The recipe in full is under [Adding a module](#adding-a-module). |
| A new file in an existing module | That module's directory, and a line for the file in the module's `add_library` source list. |
