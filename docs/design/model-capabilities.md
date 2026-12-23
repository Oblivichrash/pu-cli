# Model capability ownership

This note names the model and catalogue facts that are not a configuration dialect. It changes no runtime behavior by itself.

Which layer owns which fact is stated in [docs/layout.md](../layout.md#product-route-and-protocol); which document owns which fact is listed in [CONTRIBUTING.md](../../CONTRIBUTING.md#where-things-live).

## Model names are not a configuration dialect

A model id selects a catalogue entry. It does not normally select request fields: DeepSeek and Qwen words are sent through the route that owns them, and a model served by two protocols keeps each protocol's wire shape.

The exception is an upstream contract that itself keys a rule by model id. Such a rule stays with that route and is documented as an upstream quirk; it does not become a global `gpt_*`, `qwen_*` or `deepseek_*` switch. WorkBuddy's token floor is the current example and lives in `src/products/workbuddy/payload.cpp`.

## Configuration keys

`agents.json` keys are owned by [configuration.md](../configuration.md#agentsjson). This note only says which fields are capability facts: a model id selects a catalogue entry and does not normally select a request dialect. A sampling key a model fixes is a runtime measurement, not a configuration promise.

## Catalogue metadata

Hugging Face fields such as `pipeline_tag`, `tags`, `library_name` and `config.architectures` are discovery metadata, not a wire contract. A catalogue field becomes behavior only when it is projected into `Capabilities` or `CatalogShape` and has a consumer: a refusal, setting, UI choice or request field.

The product adapter projects native catalogue fields into canonical capabilities. Unknown means unknown: an optional capability stays absent rather than becoming false.

Probed findings that drift belong in a `*-fieldnotes.md` beside the contract. They do not become a model-family table.

Change ownership rules are stated in [layout.md](../layout.md#product-route-and-protocol).
