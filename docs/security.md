# Security

What this build admits, what it refuses, and where the line sits. This document owns the trust boundary; the field names live in [configuration.md](configuration.md#agentsjson), and a route's shape is in [web/api.md](web/api.md).

A security boundary that is off by default is not a boundary. The controls below are the default path, not an optional mode a caller turns on.

## What the server is not

`pu serve` has no authentication on `/api/*` and `/ws`, and no origin check: anyone who reaches the port can read the conversation, drive a turn, and run the agent's tools. The default bind is `127.0.0.1`, so the network interface is the control, not a credential. `PU_SERVE_BIND` and `--bind` move it; a non-loopback bind is refused unless `PU_SERVE_ALLOW_EXPOSE=1` acknowledges an authenticating proxy or VPN in front of it.

Every route names its audience in the route table (`anyone`, narrowed by nothing beyond the bind address), and a row without one does not compile. That column rather than path checks in the dispatcher keeps a route answering this machine's directories from reaching the network by omission. `anyone` is the current gap; the route table is in [web/api.md](web/api.md#rest-endpoints).

## The sandbox

`security.sandbox_root` is where every file operation lands: a relative path resolves against the workspace, and the working directory a command runs in is the root itself, so a `cd` that escapes it is not a thing the model can express. Unset, the root is the workspace.

`forbidden_patterns` is enforced at the tool execution layer rather than at the model, so a command that matches is rejected with a JSON error whatever asked for it. `approval_patterns` does not refuse: a matching command parks until a person answers, which the page shows as a card above the composer and the terminal shows as a prompt. Both lists are substring matches on the command text, so a policy is a boundary against what the model was told not to do, not a defence against a model that encodes its way around a substring.

A policy that is wrong is visible rather than silent: `pu check` and the load both report the resolved `sandbox_root`, the patterns in force, and whether a level came from the workspace or the user's file.

## Secrets

- HTTPS requests verify the certificate chain and the requested hostname, and send SNI for DNS hosts.
- Plaintext HTTP is accepted only on loopback. A remote `http://` URL is refused at the transport, before any key or prompt is sent.
- The key is the product's own environment variable. It is sent as `Authorization: Bearer`, or as `x-api-key` with `anthropic-version` on the `messages` protocol, and is written to no file, the session included.
- `${ENV}` in `agents.json` reads an environment variable at load, so a key can stay out of the file. An unset variable expands to an empty string rather than failing the load, which is worth knowing before it reaches a provider as a blank key — see [configuration.md](configuration.md#agentsjson).
- No prompt takes a key. `/model-binding` refuses a fourth argument rather than adopt a model binding with a key typed at the chat prompt, because that prompt is echo'd into the scrollback, into the terminal's own history, and into anything that captures a screen. The key is the product's own environment variable, so no file holds one either.
- A stored session holds the conversation, which is whatever was said to the model. It does not hold the key that was used to reach it.
