# Responses remote state

## Status

Proposed, not implemented.

This document records the boundary a future `previous_response_id` feature must respect. It does
not make remote continuation the default, and it does not change the current session model.

## Decision

Local session is the conversation's source of truth. Responses remote state is an optional
continuation handle, not an owner of context.

A future backend option may enable remote state explicitly:

```json
{
  "gateway": "openai",
  "protocol": "responses",
  "model": "gpt-5.1",
  "remote_state": true
}
```

The default is local replay. A request normally carries the conversation projected from the local
session. When remote state is enabled, a request may instead carry a `previous_response_id` and
only the new input. The id remains run state in `session.json`, never in `agents.json`, gateway
rows, provider config, or route config.

## Why

Responses can continue a response on the server. That can reduce repeated prompt tokens in long
agent turns, but it changes context ownership if treated as the primary conversation store.

The runtime currently depends on local session for rewind, edit, usage accounting, attachments,
tool records, cancellation, and backend switching. Moving ownership to a remote response id would
make those behaviours depend on invisible server state. Keeping the id as a cache-like handle
preserves those guarantees.

## Boundary

- Runtime owns the conversation.
- Provider owns one turn.
- Protocol owns the wire shape.
- Route owns the concrete endpoint and product styling.
- Remote response id is a continuation handle for one active Responses chain.

`previous_response_id` must not be interpreted by HTTP, gateway, or Web code. Only the Responses
provider reads and writes it on the wire, and only the runtime decides whether to persist it.

## Invalidation

The runtime must drop the stored id and fall back to local replay when any of these changes:

- gateway
- protocol
- model
- host
- api key source
- rewind
- edit of an earlier message
- failed, cancelled, timed out, or incomplete turn
- server reports the id as unknown or expired
- user clears remote state

Invalidation belongs in one runtime rule, not in separate provider or UI branches.

## Request shape

With local replay disabled remote state, the request carries a normal item-based input and current
`instructions`. With remote state enabled, the request carries `previous_response_id` plus only the
new turn input. `instructions` is still sent each turn because system prompt is agent
configuration, not remote conversation state.

Tool results must keep their `call_id` so they can be sent as Responses `function_call_output`
items. If that mapping is unavailable, remote continuation must be refused or invalidated.

## Capabilities

A future implementation should add a small capability declaration to protocol and route metadata
so callers ask whether remote continuation is supported rather than comparing protocol names.

Do not add capability fields before there is a consumer. The first consumer should be the runtime
check that rejects `remote_state: true` on a protocol or route that cannot carry it.

## Web UI

The first interface is configuration, not a raw id field. The page may offer an advanced option
such as "Continue remotely when available". It must not display or edit `previous_response_id`.

A status line may say that remote continuation is on, and a clear action may drop the id. Both are
runtime state views, not provider wire fields.

## Test plan

Before implementation, preserve current Responses parity tests for text, tool calls, usage,
completion, error, and cancellation.

Implementation tests must cover:

- default requests do not send `previous_response_id`
- enabled requests send the stored id
- enabled requests send only the new input
- `instructions` remains present
- response id is read from completion
- failed, cancelled, incomplete, and errored turns do not store an id
- rewind, edit, gateway, protocol, model, and host changes invalidate the id
- unknown or expired id triggers local replay
- old sessions without remote state load normally

## Revisit triggers

Implement this feature only when one of these becomes true:

- long agent turns make prompt replay a measurable cost
- users explicitly need server-side continuation across turns
- tool chains require server state that cannot be reconstructed locally
- a provider exposes stable documented response-state semantics

Until then, Responses remains a wire protocol. It does not replace the local session model.
