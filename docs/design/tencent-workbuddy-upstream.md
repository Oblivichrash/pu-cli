# WorkBuddy / Tencent upstream contract

This records the upstream facts that `pu` targets directly. It is a design note, not a claim about what the current build already implements. A model or endpoint answer from the upstream decides a request; this page only names the paths, fields and translation boundaries that the implementation has to follow.

## Upstream entrances

- `https://www.workbuddy.cn` is the current domestic product entrance.
- `https://copilot.tencent.com` is a trusted alternate entrance used before `1.1.2` and still kept as a fallback front door.
- `https://wb.tencentbuddy.com` is the fallback after a front-door failure.

The upstream client uses the first two as front doors and switches to the fallback when a front door fails. DNS failures switch IP first; `408`, `502`, `503` and errors without an HTTP status switch entrance first. Each entrance has its own failure budget. This history explains why `copilot.tencent.com` appears in older configurations; it is not the current domestic default.

`pu` names `https://www.workbuddy.cn/v2` as the Tencent default address. `https://copilot.tencent.com/v2` remains usable as an explicit alternate base, but is not the default.

## Direct paths

- Chat: `POST /v2/chat/completions`
- Catalogue: `GET /v3/config`
- Enterprise catalogue: merge `GET /console/enterprises/{enterpriseId}/config/models` with `/v3/config`
- Catalogue cache: one hour on success; five minutes on failure. A cached failure is remembered as a failure and rethrows the read error, so an outage never becomes an empty catalogue.

`pu` builds the chat URL by appending `/chat/completions` to the configured base. With `https://www.workbuddy.cn/v2` that becomes `https://www.workbuddy.cn/v2/chat/completions`. `TencentCatalogUrl` replaces the `/v2` suffix with `/v3/config`, which matches the upstream catalogue path. Enterprise catalogue merging and cross-realm capability intersection are still migration work.

## Protocol target

`pu` targets the upstream directly. It does not route through another local service and does not depend on any client-facing `/v1/*` surface. The supported route is `chat-completions`: `POST {base}/chat/completions`. With the default base that is `https://www.workbuddy.cn/v2/chat/completions`.

## Catalogue fields

The upstream `/v3/config` answer is the source of truth. `pu` should project its fields directly into `Capabilities` and `/api/catalogue`:

- `supportsReasoning` → `supports_reasoning`
- `reasoning.canDisableThinking` → `can_disable_thinking`
- `onlyReasoning` → `only_reasoning`
- `supportsImages` → `supports_images` and `modalities.input=["text","image"]`
- `reasoning.supportedEfforts` → `reasoning_supported_efforts`
- `reasoning.defaultEffort` → `reasoning_default_effort`
- `supported_reasoning_levels` is the compatible array derived from `reasoning_supported_efforts`, omitting empty strings, `off` and `none`

Zero-value fields are omitted instead of invented. Default efforts are emitted only when they are non-empty and present in the effort list. A bare model name that exists in several realms declares only the capabilities shared by those realms; explicit `cn:` or `global:` names can declare one realm's capabilities.

`pu` reads these fields from `/v3/config` into `Capabilities` and `/api/catalogue`: the flat reasoning, image, token and credit fields, plus nested `reasoning.canDisableThinking`, `reasoning.supportedEfforts` and `reasoning.defaultEffort`. The compatible reasoning-level array is derived from the supported efforts, and image support adds the text and image input modalities. The catalogue projection, thinking menu and catalogue cache are implemented; enterprise merging and cross-realm intersection are not.

## Reasoning effort

The upstream client path applies DeepSeek `thinking` rewriting first, then effort normalisation. The rank table is `off < minimal < low < medium < high < xhigh < max`.

- A supported requested effort is passed through unchanged.
- A request above every supported effort falls to the highest supported effort below it.
- A request below every supported effort rises to the lowest supported effort.
- An unknown model, missing effort table, absent effort field or unranked word passes through unchanged.
- `off` is known; if the model does not list it, the request rises to the lowest supported effort rather than being deleted.
- `none` is unranked and is not translated to `off`.
- `ultra` is unranked and is not translated to `max`.
- DeepSeek `thinking.type="disabled"` is the explicit off path: it removes both `reasoning_effort` and `reasoningEffort`.

`pu` sends a chosen word unchanged on routes that do not own a vendor-specific rewrite. On the Tencent route it reads the selected model's effort list from the cached catalogue and applies this rank table. An unsupported word between two supported words takes the nearer supported word; a word above or below the supported range takes the nearest end. `off`, `none` and `ultra` keep the meanings stated above. A DeepSeek `thinking.type="disabled"` marker removes both effort fields before the request leaves.

## Stream normalization

Parallel tool calls are accumulated by their stream `index`; a missing index falls back to the call id, and arguments accumulate in the right slot. The first `[DONE]` ends the visible stream, and a tool call whose arguments never became valid JSON is dropped when the stream ends without that sentinel. Upstream business codes are classified before they become errors: queue and load codes may be repeated after their own wait hint, while capacity, quota and refusal codes are surfaced to the caller.

## Chat history normalization

The Tencent chat payload normalizes history before it leaves: adjacent assistant tool calls merge, non-tool messages that sit between a call and its result move behind the result, and orphaned calls or results are dropped.

## Errors and model names

`pu` selects models from the upstream catalogue by the `model` named in `agents.json`. It does not maintain a client-default-model rewrite table. A caller that needs a different upstream model names it explicitly.

Structured error translation remains future work.

## Migration order

The upstream fact source, direct `/v3/config` catalogue projection, catalogue caching, model-aware effort normalisation and DeepSeek `thinking` rewrite are implemented. The remaining order is:

1. Add enterprise merging and cross-realm capability intersection.
2. Add structured error translation when a second client protocol is introduced.
