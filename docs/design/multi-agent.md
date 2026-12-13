# Multi-Agent Design

Status: design only. This document records the direction before implementation; it changes no runtime behavior.

The current page is built around one `Runtime`, one session, one transcript, one composer and one `/ws` connection. The next page will hold several agents at once. An agent here is a served, addressable unit with its own transcript, session, tools, capabilities and input modes. Voice is a capability of an agent, not a separate kind of agent.

## Goals

- Show several agents in one page, each with its own transcript and input surface.
- Let every agent's state be addressed explicitly: `agent_id`, `turn_id`, `block_id` and `approval_id`.
- Render text and voice entry points from server-declared capabilities, so a page never shows a dead voice control.
- Make child-agent permissions a subset of the caller's permissions, with approval routed back to the user who asked.
- Leave a clean place for OIDC without making authentication carry permissions it cannot express.

## Non-goals

- No coroutine rewrite in the first implementation.
- No OS sandbox abstraction in the first implementation; process isolation arrives when an agent is not trusted.
- No final UI layout. Side-by-side panels, a tab strip and a drawer are page concerns; the protocol does not choose between them.
- No OIDC provider choice. This document defines the hook, not an issuer.

## The unit: AgentSlot

`Runtime` stays single-active-agent. A process does not make one `Runtime` multiplex many agents; it owns one slot per agent. That keeps the current turn, session and toolbox invariants local and makes failures attributable.

```text
AgentRegistry
  AgentSlot(agent_id)
    config
    Runtime
    SessionRunner
    Session
    Pager
    capabilities
    input_modes
    principal
    parent_agent_id
    status
```

`AgentRegistry` owns the map from `agent_id` to `AgentSlot`. A slot owns one worker, one current session and one approval channel. Cross-agent messages go through the registry; they do not reach into another slot's session directly.

## Wire identity

No server frame is interpreted without an `agent_id`. No turn frame is complete without a `turn_id`.

```json
{"type":"run","agent_id":"researcher","turn_id":"t-1","payload":{"text":"..."}}
{"type":"block_delta","agent_id":"researcher","turn_id":"t-1","payload":{"id":"b1","text":"..."}}
{"type":"approval_ask","agent_id":"writer","turn_id":"t-2","payload":{"approval_id":"a-1","command":"..."}}
{"type":"approval_resolve","agent_id":"writer","turn_id":"t-2","payload":{"approval_id":"a-1","allow":true}}
```

`block_id` is unique within a turn. `approval_id` is unique within a turn and binds the answer to the command that asked. A cancel names the exact `agent_id` and `turn_id`; it never cancels another agent's work.

REST resources also name the agent:

- `GET /api/agents` lists agents, their display names, capabilities and input modes.
- `GET /api/agents/{agent_id}/session` reports the session in force.
- `GET /api/agents/{agent_id}/history` reports stored turns.
- `GET` and `POST /api/agents/{agent_id}/settings` read and write session settings.
- `GET` and `POST /api/agents/{agent_id}/endpoint` read and write that agent's endpoint.
- `POST /api/agents/{agent_id}/rewind` steps back in that agent's conversation.

The WebSocket stays multiplexed: one `/ws` connection per page, with `agent_id` on each frame. A separate socket per agent would multiply reconnect, watchdog and "already open" rules; a multiplexed socket has one transport state and routes by id. Realtime voice keeps its own `/v1/realtime?agent_id=...` upgrade, because the upstream protocol is full duplex audio rather than the page's turn frames.

## Page state

The page's single `PU` object becomes a registry of per-agent state:

```text
PU.agents[agent_id] = {
  info,
  transcript,
  composer,
  isStreaming,
  stopRequested,
  currentAssistantBlocks,
  currentAssistantEl,
  approval,
  watchdog,
  usageTotal
}
PU.activeAgent
```

All handlers dispatch by `agent_id`. A frame for an unknown agent is ignored and logged on the server; it is never delivered to another agent's transcript. The frame handler table remains one table, not one handler stack per agent.

## Text, voice and capabilities

The server publishes capabilities rather than the page guessing from model names:

```json
{
  "id": "voice-expert",
  "name": "Voice Expert",
  "input_modes": ["text", "voice"],
  "voice": {"realtime": true, "transcribe": true, "speak": true},
  "tools": ["read_file"],
  "capabilities": {
    "fs": {"read": ["docs/"], "write": []},
    "net": {"hosts": []},
    "delegate": []
  }
}
```

A panel renders a text composer when `text` is listed. It renders a voice control only when `voice` is listed and the relevant `voice` flags are true. A voice agent can still have a text box; the two are input modes of one transcript, not separate agents. This replaces the earlier "hide voice until it is known" rule with an explicit disclosure: the server says what the agent can do and the page follows that answer.

## Concurrency

No coroutines in the first implementation. Each `AgentSlot` gets one `SessionRunner` worker. A slot accepts one active turn and queues later turns; different slots run in parallel. This is enough for a handful of visible agents and maps directly onto the current `ProcessInput` call, cancel token and frame pipeline.

A coroutine rewrite would cross provider streaming, tool execution, cancellation and Boost.Asio's strand model at once. It becomes worthwhile only if there are many lightweight agents or one turn needs a large number of concurrent I/O operations. Until then it adds platform risk without simplifying the page.

## Capability security

Permissions are capabilities, not Android-style static app permissions. Agents are created and destroyed during a conversation, so a capability is bound to an agent, a principal and a turn.

Rules:

- Default deny. A capability absent from the manifest is not granted.
- A child receives only the subset of its parent's capabilities that the parent explicitly grants.
- A child cannot widen `tools`, `fs`, `net`, `delegate` or `approval` through its own `agents.json`.
- A dynamically generated child may choose persona, model and prompt; it cannot mint authority.
- Approval belongs to the principal who started the chain. The answer returns to the page panel that owns the turn.
- A capability expires with its turn unless explicitly bound to a longer-lived agent session.
- Vendor keys stay in environment variables owned by the server. Untrusted child processes do not inherit them.
- Every tool call and delegation is logged with `principal`, `agent_id`, `parent_agent_id` and `turn_id`.

This also changes the current delegation limitations: the parent sandbox becomes the upper bound for child work, and "the child wrote its own agents.json" stops being a way to acquire tools.

## Isolation levels

| Level | Shape | Use |
| --- | --- | --- |
| 0 | Trusted, read-only, same process, independent workspace | Research and summarizer agents with no mutating tools |
| 1 | Trusted, same process, explicit tool allowlist and approval route | Normal user-created agents |
| 2 | Untrusted, separate process, JSON-RPC over stdio or local socket | Agents created from model text or given network access |
| 3 | OS sandbox: namespaces/seccomp, sandbox profile, job object | Running code or opening untrusted files |

Process isolation is a security boundary; a separate workspace is only a state boundary. Level 2 is the first level that should be called isolated. A child process starts with a clean environment, a working directory fixed to its granted root, no inherited API keys, and network access only through a parent-mediated proxy or a host allowlist. Its lifecycle is bound to the parent turn.

## Subsequent agents

A subsequent agent is a child `AgentSlot`, not a hidden continuation of the caller's session. The parent supplies a capability token at creation time. The slot stores:

```text
parent_agent_id
principal
granted_capabilities
expires_at
```

The child's `agents.json` may describe who it is and how it answers. It may not describe what it is allowed to do beyond the grant. If the file names an ungranted tool, path or delegate, the slot is refused before any turn is sent.

## OIDC hook

OIDC can be added, but only after `agent_id`, `principal` and capability are first-class. Authentication answers who is calling; capabilities answer what that caller may do. OIDC does not replace the capability model.

The route table gains a principal-aware audience model:

```text
Principal
  issuer
  subject
  groups / roles
  scopes
```

Routes and slots check scopes such as `agent:list`, `agent:read`, `agent:run` and `agent:admin`. WebSocket attach and run frames carry a short-lived ticket or authenticated cookie, because browsers cannot set arbitrary headers on a WebSocket handshake. Browser login uses Authorization Code with PKCE. Token verification checks issuer, audience, expiry and signature, with JWKS refresh.

If `pu serve` remains loopback and single-user, OIDC can wait. If it is exposed to a network or multiple users, OIDC lands before exposure; the current `PU_SERVE_ALLOW_EXPOSE` escape hatch is not an authentication system.

## Rollout

1. Protocol first: add `agent_id` and `turn_id` to every REST and WS message; introduce `AgentRegistry` and `AgentSlot`.
2. State split: move transcript, composer, streaming, approval and watchdog state into `PU.agents[agent_id]`.
3. Capability manifest: publish capabilities and input modes; enforce tool, fs, net and delegation grants.
4. Process isolation: add level 2 for untrusted agents; keep level 1 for normal agents.
5. OIDC: introduce `Principal`, route scopes and WS authentication once agent ownership is stable.

The order matters. Doing UI panels first would hard-code global state; doing OIDC first would attach identities to routes that do not yet know which agent they authorize; doing process isolation first would define an IPC protocol around capabilities that do not exist yet.
