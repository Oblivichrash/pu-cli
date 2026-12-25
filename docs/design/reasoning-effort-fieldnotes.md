# Field notes

Current upstream facts that the user-facing contract does not carry.

## Reasoning effort

Native reasoning vocabularies on the products this build talks to. The user-facing contract is in [reasoning-effort.md](reasoning-effort.md); the canonical scale is not repeated here.

| Route | Native words | How an unknown word is refused |
|---|---|---|
| deepseek `chat-completions` | `none, minimal, low, medium, high, xhigh, ultra, max` | `422` naming the set |
| deepseek `responses` | `none, minimal, low, medium, high, xhigh, ultra, max` | `422` naming the set |
| nim `chat-completions` | `none, minimal, low, medium, high, xhigh, max` | `400` naming the set |
| nim `responses` | `none, minimal, low, medium, high, xhigh, max` | `400` on `reasoning.effort` |
| workbuddy `chat-completions` | `off, minimal, low, medium, high, xhigh, max` | `400` |
| ollama `chat-completions` | `none, minimal, low, medium, high, xhigh, ultra, max` | `400` naming the set |

A local `llama.cpp` server publishes its chat template levels through `chat_template_caps.reasoning_effort_levels` on `/props`: `none minimal low medium high xhigh max`.

`none` and `off` both mean that reasoning is disabled. They are different native spellings of canonical `off`, not different intensities. `max` and `ultra` are distinct native levels and are never converted into one another.

## Sampling keys a model fixes

What a model refuses of the sampling keys an endpoint carries. The code side -- how a refusal is answered -- is in [runtime.md](../runtime.md).

| Model | Key | What it answers |
|---|---|---|
| `moonshotai/kimi-k3.1-pro` | `top_p` | `400` for any value but 0.95 |
| `moonshotai/kimi-k3.1-pro` | `temperature` | `400` outside 0 to 1 |
| `minimaxai/minimax-m3.1-flash` | `top_p` | `200` at 0.92 |

```
Validation: `top_p` is fixed at 0.95 for this model; received 0.92. Omit `top_p` or set it to 0.95.
```

```
Validation: `temperature` must be between 0 and 1 (inclusive) for this model; received 2.
```

A model that fixes a key is not a route that fixes it: the two models above answer on the same `nim` `chat-completions` route, and the catalogue carries no sampling key. The refusal is therefore the only place the fact is readable, and the build reads it there.

The endpoint keeps the value the reader chose. The turn goes without the key, and the reader is told which key and why, so the file can be changed to the value the model wants.
