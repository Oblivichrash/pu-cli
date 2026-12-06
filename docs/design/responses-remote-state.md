# Responses remote state

## Status

Implemented. The handle is memory, not transcript.

## Decision

The local session is the conversation's source of truth. A `responses` route may continue from
the server's state: the handle one round earns is the next round's prefix, so a turn sends
`previous_response_id` and only the input that follows the last assistant item. `instructions`
is sent every turn — the system prompt is agent configuration, not remote state.

## Wiring

- `Session` holds one `Continuation` — the `response_id` and the backend fingerprint it answers
  for. Never serialized; a restart replays.
- `Runtime` hands the slot to a turn only when the route's `server_state` capability is set, and
  clears it on backend switch, agent switch, and rewind.
- `Executor` offers the handle when the fingerprint names the backend in force, and stores each
  reply's `response_id` back. A failed round clears it.
- `ResponsesProvider` is the only code that reads or writes the field on the wire.

## Refusal

A product that refuses the handle — expired, or never implemented — costs one attempt: the
provider replays the local history whole, and the reply earned that way earns no handle, so the
refusal is paid once per session rather than every turn.

## Product support

Observed against the live products, not assumed:

| Product | `previous_response_id` | Observed |
| --- | --- | --- |
| openai | yes | The protocol's own; state is stored server-side |
| nvidia | no | 501 `previous_response_id is not supported`. The route also answers per model: a model the product does not route there answers 404 |
| tencent | — | The route forwards but answers `upstream_error` to every turn tried — four models, both input shapes, either stream mode — while the chat route streams fine on the same credentials. No row declares it |
| others | — | The protocol has no such field |
