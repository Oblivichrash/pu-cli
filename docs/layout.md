# Layout

Where a file belongs and which direction its dependencies may point. [configuration.md](configuration.md) owns the external model-binding contract; [providers.md](providers.md) owns the wire differences.

## Dependencies

- **Boost.Beast / Asio** — HTTP and WebSocket client and server.
- **Boost.JSON** — every JSON surface, through `include/pu/core/json.hpp`.
- **Boost.ProgramOptions** — CLI parsing.
- **OpenSSL** — TLS.
- **spdlog** — logging.

`core/` is the leaf. Higher modules may read it; it never reads them. The linker enforces the edges below.

## The tree

```text
src/
├── core/       # logging, platform, process, HTTP, SSE, retry, base errors
├── llm/        # providers, wire protocols and wire-frame capture
│   └── protocols/    # one directory per wire protocol
├── products/   # product vocabulary, catalogue readers and route adapters
├── config/     # agents.json, setup and resolved bindings
├── session/    # conversation graph, usage and receipt provenance
├── tools/      # tools the model invokes, and the pager their results are read through
│   └── <tool>/     # one static library per extracted tool, joined in tools/CMakeLists.txt
├── mcp/        # MCP transports and client
├── runtime/    # runtime, executor and command router
├── serve/      # HTTP/WebSocket server
├── cli/        # commands, flags and terminal output
├── app/        # composition root: assembles Runtime from its collaborators
└── main.cpp
```

Each module has its own `CMakeLists.txt` listing sources by hand; the root CMakeLists wires modules. `products/` has one static library per product (link-time isolation) joined explicitly in `src/products/registry.cpp`, with no static self-registration so product order is readable. `tools/<name>/` follows the same pattern: one static library per extracted tool, listed explicitly in `src/tools/CMakeLists.txt`, with `src/tools/tool.hpp` as the shared interface. `src/products/support.hpp` holds shared descriptor construction; product directories do not repeat `product` in filenames. Public headers live in `include/pu/`; implementation-only headers stay beside their sources. `core/`'s headers are all public: the services it owns (errors, platform, process, HTTP, SSE, logging, text, URL) are the contract every module above it includes, so they sit under `include/pu/core/` instead of behind a private `src/` path. Each protocol owns a directory under `src/llm/protocols/` listed in `src/llm/CMakeLists.txt`, but is not its own target. [web/ui.md](web/ui.md) owns `web/`'s script split and load order (`web/index.html`).

## Module edges

| Module | Links | Owns |
|---|---|---|
| `pu_core` | nothing | base services, the lowest error categories, the shared auth/route-request/content/tool-catalog vocabulary |
| `pu_product_*` | `pu_core` | one product's descriptor and product facts |
| `pu_product_registry` | all products | the product vocabulary, the explicit product list and route readers |
| `pu_llm` | `pu_core`, `pu_product_registry` | providers and protocols; the product registry is where `Protocol`, `ModelBinding` and `RouteAdapter` live |
| `pu_config` | `pu_product_registry` | agent table, setup and resolved bindings |
| `pu_session` | `pu_config`, `pu_llm`, `pu_product_registry` | conversation, usage and receipt provenance |
| `pu_mcp` | `pu_core`, `pu_config` | MCP client and transports |
| `pu_tool_web_search` | `pu_core` | the `web_search` tool: query construction and result rendering |
| `pu_tool_voice` | `pu_core`, `pu_llm`, `pu_config` | the `speak` and `transcribe` tools |
| `pu_tools` | `pu_session`, `pu_config`, `pu_tool_web_search`, `pu_tool_voice` | built-in tools, policy and the pager their results are read through |
| `pu_runtime` | `pu_session`, `pu_mcp`, `pu_tools` | turn execution and command routing |
| `pu_app` | `pu_runtime`, `pu_tools`, `pu_core` | composition root: `BuildRuntime` owns one `Runtime` and assembles its collaborators, `RegisterBuiltinTools` registers concrete built-in tools |
| `pu_serve` | `pu_runtime`, `pu_llm`, `pu_product_registry` | Web API and page serving |
| `pu_cli` | `pu_serve`, `pu_app` | human-facing commands and output |

`products` never reaches up into `llm`: the vocabulary both sides need (`AuthSpec`,
`RequestStyle`, `provider_errc`, `ContentBlock`, `TokenUsage`, `ToolCatalog`) lives in `core/`.
A vocabulary type stays in the header of the concept it belongs to rather than in a header of
its own: `Cost` sits with `ContentBlock` in `pu/core/content.hpp`, `SecurityPolicy` with
`ToolTypes` in `pu/core/tool_types.hpp`, and the one id generator with the content block that
needs it. `pu/core/provider_error.hpp` is the error vocabulary's home — its category is still
named `pu.llm`, because the outcomes it names are the provider's.
`tools` never reaches up into `runtime`: `core::ToolCatalog` is the contract between the
executor and the toolbox. The edges above are the ones the linker enforces; an include that
points up a module is a design mistake, not a build error.

A translation unit that outgrows one job is cut along a behaviour seam, not a line count:
`src/serve/serve_http_routes.cpp` keeps dispatch, attachments and file serving while
`src/serve/serve_api_routes.cpp` holds the `/api/*` handlers; `src/runtime/runtime.cpp` keeps
lifetime and the turn loop, `src/runtime/runtime_bindings.cpp` resolves the endpoint,
transcription and search settings the current agent and the user's overrides add up to, and
`src/runtime/runtime_delegate.cpp` holds the one entry point that constructs a second
`Runtime` for another directory. All halves still define members of the same class, so only
the private `impl_` type is shared, and the turn bookkeeping both the turn loop and the
delegating entry point need is declared in `src/runtime/runtime_turn.hpp` and defined in
`src/runtime/runtime_turn.cpp`.

`pu` is the only executable. `probe` and `models` live in `pu_cli` because they read a provider without owning a session.

A record belongs to the layer that parses it: `McpServerConfig` lives in `config/` because `mcp/` reads it, while `SecurityPolicy` lives in `core/` because the shared tool context carries it.

## Product, route and protocol

A **product** is an API offering, a **protocol** is a wire format, and a **route** is one product speaking one protocol. `include/pu/products/product.hpp` owns `ProductId`, `Product` (identity, key environment, routes, billing), `RouteSpec` (protocol, default address, adapter factory, key requirement, reasoning control, usage shape) and `Products()`/`FindProduct()`/`ProductForId()`.

`ProtocolSpec` is the only copy of protocol-owned facts (path, provider, request body, stream framing, tool shape, attachment encoding, auth scheme). `RouteSpec` may override a route's auth when an upstream endpoint differs from its protocol; `ListingTarget` owns the auth of a catalogue endpoint. `RouteAdapter` under `src/products/<product>/` owns catalogue reading, headers, native reasoning vocabulary, native business-code classification and product request rewrites; shared construction is in `src/products/support.hpp`. Canonical user values live in `include/pu/products/reasoning.hpp` and normalized model profiles in `include/pu/products/profile.hpp`; native reasoning words stay inside adapters. A product's listed routes are the support matrix enforced by `products::RouteSpecFor`.

The same split governs changes:

- A new wire field belongs to the protocol that carries it.
- A catalogue reader, listing probe or route adapter belongs to `products/`, because the catalogue endpoint is a product fact.
- A new auth scheme belongs to the protocol that carries it; a route-specific override or a catalogue endpoint's auth belongs to the product route. A new address, header, catalogue, request rewrite or usage alias belongs to a product route. Billing belongs to the product.
- A new canonical reasoning value belongs to the shared domain and requires an explicit mapping in every effort route that can carry it.
- A new capability belongs to the catalogue when the model publishes it and a consumer acts on it.
- A user-facing sampling setting may live in `ModelBinding` as a configuration carrier, but its wire field stays owned by the protocol that sends it; it enters protocol configs and refusal replay only where the protocol carries it.
A model id selects a catalogue entry, not a request dialect: a model served by two protocols keeps each protocol's wire shape. An upstream contract that keys a rule by model id stays with that route as an upstream quirk rather than becoming a global `gpt_*`, `qwen_*` or `deepseek_*` switch. Discovery metadata such as Hugging Face's `pipeline_tag`, `tags`, `library_name` and `config.architectures` becomes behavior only when a product adapter projects it into `Capabilities` or `CatalogShape` and a consumer acts on it; unknown capabilities stay absent rather than becoming false. Drifting upstream facts belong beside their route, not in a model-family table.

## Usage and billing

`products::UsageShape` names usage aliases on a route when one protocol uses different names; the protocol owns the parser and its native fields. `products::Billing` belongs to the product (one reported cost field and unit shared by all its routes); upper layers never branch on product id, and no layer converts units or invents a price formula. See [providers.md](providers.md#usage-and-billing) for the field names.

## Adding code

| What | Where it lands |
|---|---|
| A product | `src/products/<product>/`, its own `CMakeLists.txt` and static library, and one registry entry |
| A protocol | `src/llm/protocols/`, one `ProtocolSpec` row, and a provider only if its parser differs |
| A file in a module | that module's directory and its hand-written CMake source list |
| A public value type | `include/pu/<module>/`; implementation-only details stay under `src/<module>/` |
| A new integration | a module beside `tools/` or `mcp/`, with one dependency edge from `runtime/` |

Wire differences are in [providers.md](providers.md); document ownership is in [CONTRIBUTING.md](../CONTRIBUTING.md#where-things-live).
