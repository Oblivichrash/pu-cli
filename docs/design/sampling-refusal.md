# Sampling keys a model fixes, as the models answer it

What a model refuses of the sampling keys an endpoint carries, measured rather than assumed. The code side -- how a refusal is answered -- is in [runtime.md](../runtime.md); this page records what was observed and when.

Measured 2026-12-07 against the accounts this machine holds. No key is written here.

| Model | Key | What it answers | How it was read |
|---|---|---|---|
| `moonshotai/kimi-k3.1-pro` | `top_p` | `400` for any value but 0.95 | the message below |
| `moonshotai/kimi-k3.1-pro` | `temperature` | `400` outside 0 to 1 | the message below |
| `minimaxai/minimax-m3.1-flash` | `top_p` | `200` at 0.92 | the same request the model above refused |

The refusals, as they came back:

```
Validation: `top_p` is fixed at 0.95 for this model; received 0.92. Omit `top_p` or set it to 0.95.
```

```
Validation: `temperature` must be between 0 and 1 (inclusive) for this model; received 2.
```

A model that fixes a key is not a route that fixes it: the two models above answer on the same `nvidia` `chat-completions` route, and the catalogue says nothing about either -- the model entry carries the window, the modalities and the tool flag, and no sampling key. The refusal is therefore the only place the fact is readable, and the build reads it there.

The endpoint keeps the value the reader chose. The turn goes without the key, and the reader is told which key and why, so the file can be changed to the value the model wants.
