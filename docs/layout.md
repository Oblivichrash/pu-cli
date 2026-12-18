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
├── paging/     # budgets, cursors and pagers for tool output and history
├── llm/        # providers and wire protocols
│   └── protocols/    # one directory per wire protocol
├── model/      # product, binding, profile and reasoning value objects
├── products/   # one directory and static library per product, plus the registry
├── config/     # agents.json, setup, resolved model bindings
├── session/    # conversation graph and usage
├── tools/      # tools the model invokes
├── mcp/        # MCP transports and client
├── runtime/    # runtime, executor and command router
├── serve/      # HTTP/WebSocket server
├── cli/        # commands, flags and terminal output
└── main.cpp
```

Each module owns a `CMakeLists.txt` beside its sources and lists them by hand; the root CMakeLists only wires the modules together. `products/` keeps one static-library target per product -- isolation between products is a link-time boundary -- while `src/products/registry.cpp` joins them explicitly. Static self-registration is deliberately absent, so product order is readable. Two vocabulary directories compile into a neighboring unit's target: `src/model/` into `pu_llm`, because its registry-facing half and the wire machinery are one interdependent unit, and `src/paging/` into `pu_core`, because paging is a leaf utility every module reads. Files inside a product directory do not repeat `product` in their names: `src/products/support.hpp` holds shared product-descriptor construction, while each product directory owns the facts that are specific to it.

`include/pu/` contains headers another module may include. An implementation-only header stays beside its source under `src/<module>/`; tests include it through the source tree.

Each protocol owns a directory under `src/llm/protocols/` with its provider and specification, and its sources are listed in `src/llm/CMakeLists.txt`. A protocol is not a target: the wire implementations share the base's provider machinery, and splitting them off would add targets without adding a boundary.

`web/` is served from the directory resolved at runtime. Its scripts are grouped by responsibility, not by module system; `web/index.html` is the load order. [web/ui.md](web/ui.md) owns that split.

## Module edges

| Module | Links | Owns |
|---|---|---|
| `pu_core` | nothing | base services, paging and the lowest error categories |
| `pu_llm` | `pu_core` | providers, protocols and model value objects |
| `pu_product_*` | `pu_llm` | one product's descriptor and product facts |
| `pu_product_registry` | all products, `pu_llm` | explicit product list and route readers |
| `pu_config` | `pu_product_registry` | agent table, setup and resolved bindings |
| `pu_session` | `pu_config` | conversation and usage |
| `pu_mcp` | `pu_core`, `pu_config` | MCP client and transports |
| `pu_tools` | `pu_session` | built-in tools and policy |
| `pu_runtime` | `pu_session`, `pu_mcp`, `pu_tools` | turn execution and command routing |
| `pu_serve` | `pu_runtime` | Web API and page serving |
| `pu_cli` | `pu_serve` | human-facing commands and output |

`pu` is the only executable. `probe` and `models` live in `pu_cli` because they read a provider without owning a session.

A record belongs to the layer that parses it. `McpServerConfig` and `SecurityPolicy` therefore live in `config/`, while `mcp/` and `tools/` read them; reversing that edge creates a cycle.

## Product, route and protocol

A **product** is an API offering, a **protocol** is a wire format, and a **route** is one product speaking one protocol.

`include/pu/model/product.hpp` owns the public vocabulary:

- `ProductId` names the products this build carries.
- `Product` holds identity, its key environment and its `routes`.
- `RouteSpec` holds the protocol, default address, route adapter factory, key requirement, reasoning control, usage shape and billing.
- `Products()`, `FindProduct()` and `ProductForId()` read the explicit registry.

The protocol owns the path, provider, request body, stream framing, tool shape and attachment encoding. `ProtocolSpec` is the only copy of those protocol-owned facts; a route does not repeat them.

A product route owns the facts that belong to one product speaking one protocol. Its `RouteAdapter` reads the catalogue, supplies headers, maps canonical reasoning values to native words, classifies native business codes and performs product-specific request rewrites. The adapter lives under `src/products/<product>/`; shared adapter construction lives in `src/products/support.hpp`. The catalogue endpoint is a product fact, so the route chooses its reader rather than inheriting one from the protocol.

Canonical user values live in `include/pu/model/reasoning.hpp`. A normalized model profile lives in `include/pu/model/profile.hpp`. The runtime, session, CLI and Web API speak those values; native reasoning words stay inside a product adapter.

A product's listed routes are the support matrix. `model::RouteSpecFor` refuses a protocol the product does not declare; a product that gains a protocol adds that route and its adapter to its descriptor.

## Usage and billing

`model::UsageShape` belongs to a route when the same protocol uses different usage names. The protocol still owns the parser and the fields that are native to it: Anthropic does not ask an OpenAI-compatible route to interpret `cache_read_input_tokens`, and Responses does not ask it to interpret `input_tokens_details`.

`model::Billing` belongs to the route. It names a reported cost field and its unit. The upper layers never branch on a product id, and no layer converts between product units or invents a price formula.

## Adding code

| What | Where it lands |
|---|---|
| A product | `src/products/<product>/`, its own `CMakeLists.txt` and static library, and one registry entry |
| A protocol | `src/llm/protocols/`, one `ProtocolSpec` row, and a provider only if its parser differs |
| A file in a module | that module's directory and its hand-written CMake source list |
| A public value type | `include/pu/<module>/`; implementation-only details stay under `src/<module>/` |
| A new integration | a module beside `tools/` or `mcp/`, with one dependency edge from `runtime/` |

The detailed wire differences and onboarding steps are in [providers.md](providers.md).
