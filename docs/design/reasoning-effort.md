# Canonical reasoning effort

The reasoning control exposed by `pu` is product-independent. A route adapter maps it to the vocabulary its upstream accepts; a protocol then encodes the resolved value in its own wire field. Native words are product facts and do not cross into the user configuration, session or ordinary Web API.

## The canonical scale

| Value | Meaning |
|---|---|
| absent, or `auto` in configuration | Send no reasoning control and let the product and model decide |
| `off` | Turn reasoning off; refused when the model does not support doing so |
| `minimal` | The lowest reasoning intensity the model offers |
| `low` | Low reasoning intensity |
| `medium` | Medium reasoning intensity |
| `high` | High reasoning intensity |
| `xhigh` | Very high reasoning intensity |
| `max` | The maximum reasoning intensity |
| `ultra` | The maximum reasoning intensity where the product exposes a distinct `ultra` level |

These names express relative intent within the selected model. They do not promise that the same name consumes the same number of tokens on different products or models.

`max` and `ultra` are distinct standard levels. The build never folds one into the other, and never maps either to another level. A route or model that does not publish the requested level refuses it.

`off` is likewise exact. It is not an alias for a low reasoning level, and a model that cannot disable reasoning refuses it.

## Resolution

A product route owns a reasoning dialect that maps canonical values to native words. The selected model's catalogue owns the canonical levels it supports.

1. An absent effort sends no control.
2. `off` is sent only when the model says reasoning can be disabled.
3. `max` and `ultra` are sent only when the model publishes that exact level.
4. For `minimal`, `low`, `medium`, `high` and `xhigh`, an unsupported level is resolved to the nearest supported canonical level. A tie chooses the lower level.
5. When the catalogue says nothing about reasoning levels, the route's own vocabulary is used.

The route returns a native value to the protocol. The protocol owns the field and shape:

- `chat-completions` sends `reasoning_effort`.
- `responses` sends `reasoning.effort`.
- `ollama-native` sends `think`, using `false` for canonical `off`.
- `messages` sends `thinking.budget_tokens` for a budget route.

## Budgets are not efforts

An Anthropic messages route carries a token budget rather than named levels. It therefore uses `reasoning_budget`, not `reasoning_effort`. A budget is never converted into an effort, and an effort is never converted into a budget: the two controls do not have a defensible common scale.

## Ownership

| Fact | Owner |
|---|---|
| Canonical values and their relative meaning | This document and `products::ReasoningEffort` |
| Native vocabulary and mapping | Product route adapter |
| Levels supported by one model | Normalized model catalogue |
| Wire field and shape | Protocol |
| Session override and user-facing value | Session and Web API |

The observed native vocabularies are in [reasoning-effort-fieldnotes.md](reasoning-effort-fieldnotes.md). They are observations that may drift; they are not the user-facing contract.
