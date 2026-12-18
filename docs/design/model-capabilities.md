# Model capability ownership

This note names the owner of each model or route fact. It changes no runtime behavior by itself.

## Owners

| Fact | Owner | Read by |
|---|---|---|
| Path, body, stream framing, tool shape and attachment encoding | Protocol | `ProtocolSpec`, `src/llm/protocols/` |
| Default address, catalogue, headers, key requirement, reasoning dialect, request rewrite, usage aliases and billing field/unit | Product route | `RouteAdapter`, `src/products/` |
| Tools, images, reasoning, supported canonical efforts and context window | Model catalogue | `Capabilities`, `ModelProfile`, `/api/catalogue` |
| A sampling key the model fixes | The model's refusal at runtime | [sampling-refusal.md](sampling-refusal.md) |
| Canonical reasoning values | Shared domain | `products::ReasoningEffort`, [reasoning-effort.md](reasoning-effort.md) |
| Counts and cost of one completed call | The protocol and route that read the reply | `TokenUsage` |

A fact moves only when its owner changes.

## Model names are not a configuration dialect

A model id selects a catalogue entry. It does not normally select request fields: DeepSeek and Qwen words are sent through the route that owns them, and a model served by two protocols keeps each protocol's wire shape.

The exception is an upstream contract that itself keys a rule by model id. Such a rule stays with that route and is documented as an upstream quirk; it does not become a global `gpt_*`, `qwen_*` or `deepseek_*` switch. WorkBuddy's token floor is the current example and lives in `src/products/workbuddy/payload.cpp`.

## Configuration keys

`agents.json` accepts the common fields `temperature`, `top_p`, `seed`, `stop`, `max_tokens`, `response_schema` and `context_window`, plus the reasoning control the selected route supports:

- `reasoning_effort` on an effort route,
- `reasoning_budget` on a budget route.

An unknown key is refused when the file is read. A reasoning key that belongs to another route is refused rather than ignored.

## Catalogue metadata

Hugging Face fields such as `pipeline_tag`, `tags`, `library_name` and `config.architectures` are discovery metadata, not a wire contract. A catalogue field becomes behavior only when it is projected into `Capabilities` or `CatalogShape` and has a consumer: a refusal, setting, UI choice or request field.

The product adapter projects native catalogue fields into canonical capabilities. Unknown means unknown: an optional capability stays absent rather than becoming false.

Probed findings that drift belong in a `*-fieldnotes.md` beside the contract. They do not become a model-family table.

## Adding a fact

- A new wire field belongs to the protocol that carries it.
- A new address, header, catalogue, request rewrite, usage alias or billing field belongs to a product route.
- A new canonical reasoning value belongs to the shared domain and requires an explicit mapping in every effort route that can carry it.
- A new capability belongs to the catalogue when the model publishes it and a consumer acts on it.
- A new sampling key becomes common only when multiple protocols can carry it; add it to `ModelBinding`, the protocol configs and refusal replay together.
- A field observed on one model remains an observation until the same answer recurs across models or routes.
