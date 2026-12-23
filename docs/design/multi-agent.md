# Multi-Agent Design

Status: current model plus future direction. Delegation and one page per agent are implemented; peer interaction and OIDC remain design direction.

## The unit: one workspace, one agent

A workspace is one agent. Its `.pu/agents.json` is complete and sovereign: the endpoint that answers, the tools it may run, the sandbox it works in, and whether it accepts delegation at all. Nothing about an agent lives outside its workspace, and no file describes two agents.

## Isolation is a practice of decomposition

Isolation exists to let work be split, not as an aim, and the boundary is chosen by what the split needs. The workspace boundary is the default and is already what the build enforces: a delegated turn is a second `Runtime` reading its own directory's `agents.json`, with its own session and its own tools -- [limitations.md](../limitations.md) owns the consequences. A process boundary arrives when an agent is not trusted; an OS sandbox arrives when it runs code or opens untrusted files. Each level is added by the trust the work demands, never speculatively.

## Interaction: delegation

Different work lives in different workspaces, and the workspaces interact the way the build already does: a parent agent asks a child workspace and gets only its answer. The ask is one request and one answer; the child's own `Runtime`, session and tools produce it, and the child's session keeps the turn. A parent holds no running conversation with a child today. The child's session persisting across asks is what a continuing conversation would be built on, and building it waits until a real need names what the handle is.

## Future peer interaction

Two agents that need an ongoing exchange will use an asynchronous message transport rather than recursive calls. A message names its conversation, turn, sender and recipient; the payload is protocol-neutral JSON, while each agent keeps its own model binding, tools and policy. Agent-to-agent traffic never carries provider-specific request fields.

Cancellation crosses the transport, every message has a stable id, and a conversation has an explicit order. A peer that needs a tool approval obtains it in its own workspace; the other agent does not answer on its behalf. This design does not change the current one-request delegation contract.

## Access is two-sided and explicit

Reaching a workspace as a sub-agent needs both sides to say yes. The parent's `delegates` list names the workspace it delegates to; the child's `agents.json` declares that it accepts delegation at all, and a workspace that has not said yes is refused rather than answered. The refusal is the child's own word: it decided who may call it.

The child's file is sovereign, so the parent does not cap it. A child whose configuration the parent wrote dynamically is trusted no further than the turn that wrote it -- the human's view of that workspace is the file on disk, and a child that must not be trusted runs in its own process rather than under a tighter file.

## Addressing: one page per agent

A workspace that wants to be talked to directly runs its own `pu serve` on its own port, and a human opens each agent at its port. One page is one agent in one workspace. The page gains no switcher and no second panel: another agent is another port, which keeps one workspace one agent true in the interface as well.

## Rejected alternative

An earlier direction multiplexed several agents into one process: an `AgentRegistry` of `AgentSlot`s, one page with a panel per agent, `agent_id` on every frame. It is rejected because the workspace is already the agent boundary the build enforces -- a registry inside one process would re-create that boundary in memory while erasing it on disk, and the page it served would show agents the user cannot inspect as files. Isolation that serves decomposition stays on disk.

## OIDC

Unchanged in stance: authentication answers who is calling, and what that caller may do is already answered by the workspace's own file. With one workspace one agent behind a loopback serve, OIDC waits until exposure makes it necessary.
