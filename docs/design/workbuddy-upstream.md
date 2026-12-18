# WorkBuddy upstream contract

This note records the upstream facts `pu` targets directly. It distinguishes implemented behavior from upstream behavior that remains a migration target.

## Entrances and paths

- Current domestic entrance: `https://www.workbuddy.cn`
- Trusted alternate: `https://copilot.tencent.com`
- Fallback entrance used by the upstream client: `https://wb.tencentbuddy.com`

`pu` uses `https://www.workbuddy.cn/v2` as its default base and sends chat requests to `POST {base}/chat/completions`. The alternate base remains usable explicitly.

The upstream client switches entrances after a front-door failure and applies a separate failure budget to each entrance. `pu` does not implement entrance failover or HTTPDNS switching; those are upstream behaviors, not current `pu` behavior.

The catalogue is `GET /v3/config`. A successful read is cached for one hour and a failed read for five minutes; a cached failure remains a failure rather than becoming an empty catalogue. Enterprise merging would combine `GET /console/enterprises/{enterpriseId}/config/models` with `/v3/config` and is not implemented.

## Protocol target

The current WorkBuddy route is `chat-completions` and talks to the upstream directly. It does not depend on a local gateway or a client-facing `/v1/*` surface. WorkBuddy may gain another protocol later; each route will then own that protocol's request and reply rules.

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

The adapter maps WorkBuddy's native `off` to canonical `off`; the other observed words already have the same spelling. A default effort is emitted only when it is present in the model's effort list. A bare model name shared by several realms declares only their common capabilities; explicit `cn:` and `global:` names can name one realm.

The projection, reasoning menu and catalogue cache are implemented. Enterprise merging and cross-realm capability intersection are not.

## Reasoning effort

The WorkBuddy route reads the selected model's effort list from the cached catalogue and applies this canonical rank:

`off < minimal < low < medium < high < xhigh < max`

A supported canonical effort maps to the same native word. A canonical level between two supported levels takes the nearer one; a level outside the range takes the nearest end. `off`, `max` and `ultra` are exact: `off` is refused when the model cannot disable reasoning, and `max` and `ultra` are never converted into one another or another level. An unknown model, missing table or absent field leaves the route vocabulary in charge.

The canonical contract is in [reasoning-effort.md](reasoning-effort.md). WorkBuddy's observed native vocabulary is in [reasoning-effort-fieldnotes.md](reasoning-effort-fieldnotes.md).

## Request and stream rules

The route's request rewrite lives in `src/products/workbuddy/payload.cpp`. It merges adjacent assistant tool calls, moves non-tool messages behind their tool results, drops orphaned calls and results, and applies the upstream token floor for the model ids that require it.

The OpenAI-compatible stream parser accumulates parallel calls by `index`, falling back to the call id. `[DONE]` ends the visible stream; without it, a tool call whose arguments never became valid JSON is dropped.

WorkBuddy business codes are classified at the route. Queue and load codes may be repeated after their wait hint; capacity, quota and refusal codes are surfaced to the caller.

## Models and errors

`pu` selects the model named in `agents.json` from the upstream catalogue. It keeps no client-default-model rewrite table.

Business-code classification is implemented. A broader structured-error translation remains future work and is not needed until another client protocol is introduced.

## Remaining order

1. Add enterprise catalogue merging and cross-realm capability intersection.
2. Add a broader structured-error translation if another client protocol requires it.
3. Add entrance failover only if `pu` needs the upstream client's availability policy.
