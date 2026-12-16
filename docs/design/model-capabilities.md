# Model capability ownership

Status: design note. It records where model facts belong; it changes no runtime behavior.

A model id selects a capability set. It does not define the request vocabulary. The same model can be served by more than one protocol, and two models behind one vendor route can accept different sampling values. The stable boundaries are therefore the protocol, the vendor route, the model catalogue, and the refusal a model gives at runtime — not the model's family name.

## The owners

| Fact | Owner | Where it is read |
|---|---|---|
| Path, body shape, stream framing, tool shape, attachment encoding, and whether a route has a reasoning field | Protocol | `ProtocolSpec`, `src/llm/protocols/`, [providers.md](../providers.md) |
| Default address, catalogue shape, request headers, product styling, and billing field and unit | Vendor route | `src/llm/vendor_table.cpp`, [providers.md](../providers.md) |
| Whether one model answers tools, pictures, reasoning, which reasoning words it lists, and how much input it holds | Model catalogue | `Capabilities`, `ModelConstraints`, `/api/catalogue`, `pu models --detail caps` |
| Which sampling key a model fixes or refuses | The model's refusal at runtime | [sampling-refusal.md](sampling-refusal.md), `src/llm/streaming_provider.cpp` |
| Which keys a reader may write in `agents.json` | The build: common fields plus the route's named keys | [configuration.md](../configuration.md), `RouteSpec::keys` |

A fact moves only when its owner changes. A model family name is not one of these owners.

## Model names are not a compatibility table

There is no `deepseek` switch and no `qwen` switch. DeepSeek reasoning words are sent unchanged, and the nested marker that looked like a way to turn reasoning off was measured inert; the top-level word is the fact that works. Qwen served through Ollama, llamacpp, or an OpenAI-compatible route uses that route's fields, and a Qwen model's template or capabilities are read from the catalogue the route answers. A name helps select a catalogue entry or label an observation; it does not decide wire fields.

The same name can also be served by more than one protocol. When that happens the protocol owns the shape, the vendor row owns the product facts, and the catalogue owns the capabilities the model publishes. A family label never becomes a fourth request format.

## Configuration keys

`agents.json` accepts the common fields — `temperature`, `top_p`, `seed`, `stop`, `max_tokens`, `response_schema`, and `context_window` — plus the route keys a binding names, such as `thinking` or `thinking_budget`. A key that is neither common nor named by the route is refused when the file is read. That is what keeps a field observed on one model from becoming a silent default on every other model.

A route-specific key is a fact about the route, not about the model's name. If two vendors speak the same protocol but only one route understands a field, the field belongs on that route's key list; it does not become a global field with a vendor check hidden in a provider.

## Hugging Face and other catalogues

Hugging Face fields such as `pipeline_tag`, `tags`, `library_name`, and `config.architectures` are useful discovery metadata. They can suggest that a model is a chat model, a reasoning model, a multimodal model, or a model for another task altogether. They are not a wire contract.

For a catalogue field to become behavior here, it must be projected into `Capabilities` or `CatalogShape` and have a consumer that acts on it: a refusal, a setting, a UI choice, or a request field. A field that only classifies models stays as observation. Probed findings that are expected to drift belong in a `*-fieldnotes.md` beside the contract, as [CONTRIBUTING.md](../../CONTRIBUTING.md) says; they do not become a model-family table.

## Adding a parameter

- A new request or stream field belongs to the protocol that carries it; document it in [providers.md](../providers.md).
- A new default address, catalogue shape, header set, or billing field belongs to a vendor route; add it to the vendor table and its document.
- A new capability belongs to the catalogue when the model or product publishes it. Add it to `Capabilities` and `CatalogShape` only with a consumer that reads it.
- A new sampling key becomes a common field only when multiple protocols can carry it. Add it to `ModelBinding`, the protocol configs, and the refusal replay together; a model that fixes the key then needs no name-based branch.
- A field observed on one model is recorded as an observation until the same answer recurs across models or routes. When it becomes behavior, express it as a route, protocol, or capability fact — not as `deepseek_*`, `qwen_*`, or another family prefix.

A model name selects a catalogue entry. It does not select a separate configuration dialect. If the same model is served by a different protocol, the protocol owns the wire and the route owns the product facts; only the catalogue may change what the model is said to support.
