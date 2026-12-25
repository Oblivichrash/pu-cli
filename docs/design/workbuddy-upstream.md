# WorkBuddy upstream contract

Upstream facts `pu` targets directly.

## Entrances and paths

- Domestic entrance: `https://www.workbuddy.cn`; trusted alternate: `https://copilot.tencent.com`; upstream client's fallback: `https://wb.tencentbuddy.com`
- `pu` defaults to `https://www.workbuddy.cn/v2` with `POST {base}/chat/completions`; the alternate base is usable explicitly
- Catalogue: `GET /v3/config`, cached one hour on success and five minutes on failure (a cached failure stays a failure, not an empty catalogue)

The route is `chat-completions` directly against the upstream, with no local gateway or `/v1/*` surface. `pu` selects the model named in `agents.json` from the catalogue and keeps no client-default-model rewrite table.

## Catalogue projection

`/v3/config` is the source of truth for model capabilities:

| Upstream field | Canonical projection |
|---|---|
| `supportsReasoning` | presence of `ReasoningSupport` |
| `reasoning.canDisableThinking` | `ReasoningSupport::can_disable` |
| `onlyReasoning` | `ReasoningSupport::requires_level` |
| `supportsImages` | image capability and text/image input modalities |
| `reasoning.supportedEfforts` | canonical `ReasoningSupport::levels` |
| `reasoning.defaultEffort` | canonical `ReasoningSupport::default_level` |

Native `off` maps to canonical `off`; the other native words already match. A default effort is emitted only when present in the model's effort list. A bare name shared by realms declares only their common capabilities; `cn:` and `global:` names select one realm.

The canonical effort contract and native words are in [reasoning-effort.md](reasoning-effort.md) and [reasoning-effort-fieldnotes.md](reasoning-effort-fieldnotes.md).

## Request, stream and errors

The route's request rewrite lives in `src/products/workbuddy/payload.cpp` (also summarized in [providers.md](../providers.md#product-request-rewrites)). The OpenAI-compatible stream parser accumulates parallel calls by `index`, falling back to the call id; `[DONE]` ends the visible stream, and without it a tool call whose arguments never became valid JSON is dropped. WorkBuddy business codes are classified at the route: queue and load codes may be repeated after their wait hint, while capacity, quota and refusal codes are surfaced.
