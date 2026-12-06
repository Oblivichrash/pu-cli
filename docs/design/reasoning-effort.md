# Reasoning effort, as the vendors answer it

What each vendor accepts in place of a thinking level, measured rather than assumed.
The code side -- which layer sends which field -- is in [providers.md](../providers.md);
this page records what was observed and when.

Measured 2026-12-06 against the accounts this machine holds. No key is written here.

## The word a level is

A level is a word the vendor's own field reads. The words are not this build's, so
there is no translation table: whatever the file or the session names goes on the wire
unchanged, and a word the vendor does not know comes back as the vendor's own refusal.

Each vendor names its whole vocabulary when it refuses an unknown one, which is how the
list below was read -- nothing here was inferred from a neighbouring level.

| Route | Words accepted | How it was read |
|---|---|---|
| deepseek `chat-completions` | `none, minimal, low, medium, high, xhigh, ultra, max` | `422` naming the set for `bogus-word` |
| nvidia `chat-completions` | `none, minimal, low, medium, high, xhigh, max` | `400` naming the set for `zzz`; `ultra` is the one refused |
| nvidia `responses` | the same seven | same refusal, on the `reasoning.effort` field |
| tencent `chat-completions` | all eight | each word answered `200` with a stream; `zzz` answered `400` |
| ollama-cloud `chat-completions` | all eight | `400 invalid reasoning value: "zzz" (must be "minimal", "low", "medium", "high", "xhigh", "ultra", "max", or "none")` |

`nvidia` is the one route that parts company: it answers 400 for `ultra` and for nothing
else, so a file that names `ultra` there fails at the turn.

## Off is a word, not a marker

`none` is the level that turns reasoning off, and every vendor above lists it. It is sent
as a top-level `reasoning_effort`.

This build used to send the nested DeepSeek marker instead:

```json
{"extra_body": {"thinking": {"type": "disabled"}}}
```

DeepSeek accepts that body with a `200` and then reasons anyway. Sent to
`deepseek-v4-pro` with the same prompt:

| Body | `reasoning_content` chunks |
|---|---|
| top-level `"reasoning_effort": "none"` | 0 |
| `extra_body.thinking.type = "disabled"` | 8 |
| no level at all | 8 |

So the marker was inert, and a turn that asked for no thinking reasoned for the same
number of chunks as one that named nothing. The marker is gone; `none` is the word.

## Aliases, and why none are kept

Some words render the same template branch as their neighbours -- `minimal` and `low`
have rendered alike on more than one model, and so have `max` and `ultra`. That is the
template's choice and it may change; collapsing them here would decide for the vendor
and would hide which word the reader actually asked for. The word is sent as named.

A local `llama.cpp` server is the clearest case for reading it at run time: it publishes
`chat_template_caps.reasoning_effort_levels` and `reasoning_effort_rejected` on
`/props`, computed from the model's own template, with aliased levels resolved to the
highest. Its candidates are `none minimal low medium high xhigh max` -- `ultra` is not
among them.

## Three facts, three owners

A level reaches the wire through three separate answers, and no one of them
decides another:

| Fact | Whose answer | Where it lives |
|---|---|---|
| Whether this route has a thinking field at all, and what it is called | This build's, from the protocol | `RouteSpec::keys` on the vendor table row |
| What a word means, and which words a vendor accepts | The vendor's | Sent unchanged; its own refusal names the set it knows |
| Which of those words this model answers | The model's | `capabilities.efforts`, read from the listing |

The first is a statement about this build, so it cannot drift. The third changes
with the model behind the same route, so it is read rather than written down. The
second cannot be read anywhere but a refusal, which is why a word is passed
through rather than translated.

A key the route does not name is refused when the file is read: a value that sits
in `agents.json` meaning nothing is a failure to state, not a default to fall back
on. A key the route does name is kept as written, because whether the word is
right is the model's answer, not this build's.

## Where the list the reader sees comes from

`/api/catalogue` carries each model's `capabilities.efforts`, read from whatever the
vendor's listing publishes under `reasoning_effort_levels`. The Web sheet offers `auto`
and `none` plus those, and says so when a model has published none. Nothing in the page
or in the config keeps a copy of the list.
