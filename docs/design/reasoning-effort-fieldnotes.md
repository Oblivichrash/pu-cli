# Reasoning effort field notes

Native reasoning vocabularies observed on the products this build talks to. These are measurements, not requirements, and may drift. The stable user-facing contract is in [reasoning-effort.md](reasoning-effort.md); the canonical scale there is not repeated here.

Measured 2026-12-06 against the accounts this machine held. No key is written here.

| Route | Native words observed | How they were read |
|---|---|---|
| deepseek `chat-completions` | `none, minimal, low, medium, high, xhigh, ultra, max` | `422` naming the set for an unknown word |
| nim `chat-completions` | `none, minimal, low, medium, high, xhigh, max` | `400` naming the set for an unknown word |
| nim `responses` | `none, minimal, low, medium, high, xhigh, max` | the same refusal on `reasoning.effort` |
| workbuddy `chat-completions` | `off, minimal, low, medium, high, xhigh, max` | each word answered `200`; an unknown word answered `400` |
| ollama `chat-completions` | `none, minimal, low, medium, high, xhigh, ultra, max` | `400` naming the accepted set |

A local `llama.cpp` server publishes the levels its own chat template renders through `chat_template_caps.reasoning_effort_levels` on `/props`. The observed candidates were `none minimal low medium high xhigh max`; `ultra` was not among them.

`none` and `off` both mean that reasoning is disabled. They are different native spellings of canonical `off`, not different intensities. `max` and `ultra` are distinct native levels and are never converted into one another.
