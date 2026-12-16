# WorkBuddy / Tencent upstream contract

This records the upstream facts that `pu` targets directly. It is a design note, not a claim about what the current build already implements. A model or endpoint answer from the upstream decides a request; this page only names the paths, fields and translation boundaries that the implementation has to follow.

## Upstream entrances

- `https://www.workbuddy.cn` is the current domestic product entrance.
- `https://copilot.tencent.com` is a trusted alternate entrance used before `1.1.2` and still kept as a fallback front door.
- `https://wb.tencentbuddy.com` is the fallback after a front-door failure.

The upstream client uses the first two as front doors and switches to the fallback when a front door fails. DNS failures switch IP first; `408`, `502`, `503` and errors without an HTTP status switch entrance first. Each entrance has its own failure budget. This history explains why `copilot.tencent.com` appears in older configurations; it is not the current domestic default.

`pu` currently names `https://copilot.tencent.com/v2` as the Tencent default address. That is a chat base on an alternate entrance, not the full chat URL and not the current domestic default. The migration should either move the default to `https://www.workbuddy.cn/v2` or keep the alternate address but state explicitly that it is a fallback.

## Direct paths

- Chat: `POST /v2/chat/completions`
- Catalogue: `GET /v3/config`
- Enterprise catalogue: merge `GET /console/enterprises/{enterpriseId}/config/models` with `/v3/config`
- Catalogue cache: one hour on success; five minutes with an empty list on failure

`pu` builds the chat URL by appending `/chat/completions` to the configured base. With `https://copilot.tencent.com/v2` that becomes `https://copilot.tencent.com/v2/chat/completions`. `TencentCatalogUrl` replaces the `/v2` suffix with `/v3/config`, which matches the upstream catalogue path. Enterprise catalogue merging, caching and cross-realm capability intersection are still migration work.

## Protocol targets

`pu` targets the upstream directly. It does not route through another local service and does not depend on any client-facing `/v1/*` surface.

| `pu` protocol | Upstream shape | Notes |
|---|---|---|
| `chat-completions` | `POST {base}/chat/completions` | Already present; the protocol owns the body and stream shape |
| `messages` | Anthropic Messages client shape translated into the upstream chat request | Target route; translation belongs to `pu` |
| `responses` | OpenAI Responses client shape translated into the upstream chat request | Target route; translation belongs to `pu` |

All three protocols converge on the same upstream chat flow. A client protocol is not a second upstream transport: `pu` translates its request into the chat body, sends it to the upstream, and translates the streamed reply back to the client protocol.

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

`pu` currently reads only `efforts`, `supports_reasoning`, `only_reasoning`, `max_input_tokens` and `credits`. Reading the remaining fields from `/v3/config` is prerequisite work for a correct thinking menu and for later protocol constraints.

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

`pu` already sends a chosen word unchanged, which is the right direction. It still needs model-aware effort normalisation and the DeepSeek `thinking.type` rewrite.

## Translation boundaries

`messages` and `responses` requests have fields that should not be copied blindly to the upstream chat body:

- Anthropic `cache_control`, `metadata.user_id`, `context_management` and thinking blocks are client-side details.
- OpenAI Responses `store`, `include`, `prompt_cache_key` and built-in `web_search` are client-side details.
- Codex `apply_patch` can become a function call and be restored in the reply.
- Images become `image_url` items after translation.
- Search is a separate capability and must not be confused with an upstream protocol field.

The current `messages` provider follows `api.anthropic.com` semantics, including thinking blocks and a required `max_tokens`. The Tencent `messages` route must follow the translation boundaries above instead.

## Errors and model names

`pu` selects models from the upstream catalogue by the `model` named in `agents.json`. It does not maintain a client-default-model rewrite table. A caller that needs a different upstream model names it explicitly.

Errors are returned in the protocol the caller used: Anthropic-shaped errors for `messages`, Responses-shaped errors for `responses`, and the corresponding stream error events after a stream has started. That structured error translation is not complete yet.

## Migration order

1. Make this page the upstream fact source and keep `providers.md` about the current `pu` implementation.
2. Read the catalogue fields above directly from `/v3/config` into `Capabilities` and `/api/catalogue`.
3. Add explicit `chat-completions`, `messages` and `responses` routes to `tencent`.
4. Translate `messages` and `responses` into the upstream chat body at the protocol layer.
5. Add catalogue caching, enterprise merging and cross-realm capability intersection.
6. Add model-aware effort normalisation and the DeepSeek `thinking` rewrite.
7. Add structured errors for `messages` and `responses`.

Until steps 1—3 are done, target state must not be described as implemented.
