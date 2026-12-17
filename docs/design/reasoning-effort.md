# Reasoning effort, as the products answer it

What each product accepts in place of a thinking level, measured rather than assumed. The code side -- which layer sends which field -- is in [providers.md](../providers.md); this page records what was observed and when.

Measured 2026-12-06 against the accounts this machine holds. No key is written here.

## The word a level is

A level is a word the product's own field reads. The words are not this build's, so the build has no general translation table: whatever the file or the session names goes on the wire unchanged, and a word the product does not know comes back as the product's own refusal. A route whose upstream contract defines its own rank table is the exception; that rewrite belongs to the route and is stated in its upstream contract.

Each product names its whole vocabulary when it refuses an unknown one, which is how the list below was read -- nothing here was inferred from a neighbouring level.

| Route | Words accepted | How it was read |
|---|---|---|
| deepseek `chat-completions` | `none, minimal, low, medium, high, xhigh, ultra, max` | `422` naming the set for `bogus-word` |
| nvidia `chat-completions` | `none, minimal, low, medium, high, xhigh, max` | `400` naming the set for `zzz`; `ultra` is the one refused |
| nvidia `responses` | the same seven | same refusal, on the `reasoning.effort` field |
| tencent `chat-completions` | all eight | each word answered `200` with a stream; `zzz` answered `400` |
| ollama `chat-completions` | all eight | `400 invalid reasoning value: "zzz" (must be "minimal", "low", "medium", "high", "xhigh", "ultra", "max", or "none")` |

`nvidia` is the one route that parts company: it answers 400 for `ultra` and for nothing else, so a file that names `ultra` there fails at the turn.

## Off is a word, not a marker

`none` is the level that turns reasoning off, and every product above lists it. It is sent as a top-level `reasoning_effort`.

The nested DeepSeek marker is not sent: DeepSeek accepts it with a `200` and then reasons anyway. Sent to `deepseek-v4-pro` with the same prompt:

| Body | `reasoning_content` chunks |
|---|---|
| top-level `"reasoning_effort": "none"` | 0 |
| `extra_body.thinking.type = "disabled"` | 8 |
| no level at all | 8 |

The marker is inert, so a turn that asked for no thinking reasoned for the same number of chunks as one that named nothing. `none` is the word.

## Aliases, and why none are kept

Some words render the same template branch as their neighbours -- `minimal` and `low` have rendered alike on more than one model, and so have `max` and `ultra`. That is the template's choice and it may change; collapsing them here would decide for the product and would hide which word the reader actually asked for. The word is sent as named.

A local `llama.cpp` server is the clearest case for reading it at run time: it publishes `chat_template_caps.reasoning_effort_levels` and `reasoning_effort_rejected` on `/props`, computed from the model's own template, with aliased levels resolved to the highest. Its candidates are `none minimal low medium high xhigh max` -- `ultra` is not among them.

## Three facts, three owners

A level reaches the wire through three separate answers, and no one of them decides another:

| Fact | Whose answer | Where it lives |
|---|---|---|
| Whether this route has a thinking field at all, and what it is called | This build's, from the protocol | `RouteSpec::keys` on the product table row |
| What a word means, and which words a product accepts | The product's | Sent unchanged; its own refusal names the set it knows |
| Which of those words this model answers | The model's | `capabilities.efforts`, read from the listing |
| Which words a route reads when a model publishes none | The product's | `RouteSpec::effort_names`, measured from the route's refusal |

The first and the fourth are statements about this build, so they cannot drift. The third changes with the model behind the same route, so it is read rather than written down. The second cannot be read anywhere but a refusal, which is why a word is passed through rather than translated.

A key the route does not name is refused when the file is read: a value that sits in `agents.json` meaning nothing is a failure to state, not a default to fall back on. A key the route does name is kept as written, because whether the word is right is the model's answer, not this build's.

## Where the list the reader sees comes from

`/api/catalogue` carries each model's `capabilities.efforts`, read from whatever the product's listing publishes under `reasoning_effort_levels`. `/api/products` carries each route's measured `efforts` beside its protocol and address. The Web sheet offers a model's own words when it publishes them; when it publishes none, the sheet uses the route's measured words. Before `/api/products` answers, the sheet has no route vocabulary to guess from. `none` is a choice only where the chosen source lists it. The menu follows a change of model, route or catalogue instead of keeping the first list it drew. Neither the page nor the config keeps a separate copy of a model's or route's list.

The WorkBuddy / Tencent catalogue publishes effort fields such as `reasoning.supportedEfforts` and a compatible `supported_reasoning_levels` projection. Reasoning words remain the upstream's own: `none` and `ultra` are not aliases, and `off` is a known rank that rises to the lowest supported effort when the model does not list it. The Tencent route applies the upstream's own model-aware rank table; the upstream contract is in [tencent-workbuddy-upstream.md](tencent-workbuddy-upstream.md). The Web sheet's route fallback stays a vocabulary for the picker, not a translation of a word on the wire.
